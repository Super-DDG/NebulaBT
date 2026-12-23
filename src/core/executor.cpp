#include "engine_core.hpp"
#include "nebulabt/core/executor.hpp"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace nebulabt {

struct ThreadPoolExecutor::Impl {
  struct State {
    std::mutex mu;
    std::condition_variable ready;
    std::deque<Job> jobs;
    ExecutorStats stats;
  };
  std::shared_ptr<State> state = std::make_shared<State>();
  std::vector<std::thread> threads;
  const size_t capacity;

  explicit Impl(size_t limit) : capacity(limit) {}

  static void run(const std::shared_ptr<State>& s) {
    while (true) {
      Job job;
      {
        std::unique_lock<std::mutex> lock(s->mu);
        s->ready.wait(lock, [&] { return s->stats.closed || !s->jobs.empty(); });
        if (s->jobs.empty())
          return;
        job = std::move(s->jobs.front());
        s->jobs.pop_front();
        ++s->stats.running;
      }
      bool threw = false;
      try {
        job();
      } catch (...) {
        threw = true;
      }
      // User captures may release their last executor reference. Destroy outside mu.
      job = {};
      {
        std::lock_guard<std::mutex> lock(s->mu);
        --s->stats.running;
        ++s->stats.completed;
        if (threw)
          ++s->stats.exceptions;
      }
    }
  }

  void close() {
    {
      std::lock_guard<std::mutex> lock(state->mu);
      state->stats.closed = true;
    }
    state->ready.notify_all();
  }

  ~Impl() {
    close();
    // A job may own the last reference. In that case workers retain State until drained.
    const auto caller = std::this_thread::get_id();
    bool on_worker = false;
    for (const auto& t : threads)
      if (t.get_id() == caller)
        on_worker = true;
    for (auto& t : threads) {
      if (on_worker)
        t.detach();
      else
        t.join();
    }
  }
};

ThreadPoolExecutor::ThreadPoolExecutor(size_t workers, size_t capacity)
    : impl_(std::make_unique<Impl>(capacity)) {
  if (!workers || !capacity)
    throw std::invalid_argument("workers and queue capacity must be positive");
  impl_->threads.reserve(workers);
  for (size_t i = 0; i < workers; ++i)
    impl_->threads.emplace_back(&Impl::run, impl_->state);
}

ThreadPoolExecutor::~ThreadPoolExecutor() = default;

Admission ThreadPoolExecutor::trySubmit(Job job) {
  if (!job)
    throw std::invalid_argument("empty executor job");
  auto& s = *impl_->state;
  {
    std::lock_guard<std::mutex> lock(s.mu);
    if (s.stats.closed || s.jobs.size() >= impl_->capacity) {
      ++s.stats.rejected;
      return s.stats.closed ? Admission::Closed : Admission::Full;
    }
    s.jobs.push_back(std::move(job));
    ++s.stats.accepted;
  }
  s.ready.notify_one();
  return Admission::Accepted;
}

void ThreadPoolExecutor::close() { impl_->close(); }

ExecutorStats ThreadPoolExecutor::stats() const {
  auto& s = *impl_->state;
  std::lock_guard<std::mutex> lock(s.mu);
  auto snapshot = s.stats;
  snapshot.queued = s.jobs.size();
  return snapshot;
}

CancellationToken::CancellationToken(std::shared_ptr<std::atomic<bool>> flag)
    : flag_(std::move(flag)) {}

bool CancellationToken::stopRequested() const noexcept { return flag_->load(); }

namespace detail {
namespace {
using Status = BT::NodeStatus;
struct Activation {
  std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>>(false);
  std::atomic<bool> settled{false};
  Done done;

  void fail(const char* code, const std::string& message) {
    if (!settled.exchange(true)) {
      stop->store(true);
      done(Status::FAILURE, {{"__fail_code", code}, {"__fail_message", message}});
    }
  }

  void run(const BlockingWork& work, const WorkContext& request) {
    if (settled.load())
      return;
    if (stop->load()) {
      fail("WORK_CANCELED", "handoff before work started");
      return;
    }
    WorkResult result;
    try {
      result = work(request);
    } catch (const std::exception& error) {
      fail("WORK_EXCEPTION", error.what());
      return;
    } catch (...) {
      fail("WORK_EXCEPTION", "unknown worker exception");
      return;
    }
    if (!settled.exchange(true))
      done(result.status, std::move(result.outputs));
  }
};
} // namespace

class BlockingAction final : public NebulaAction {
public:
  BlockingAction(std::shared_ptr<Executor> executor, BlockingWork work, BT::PortsList ports,
                 std::chrono::milliseconds deadline)
      : executor_(std::move(executor)), work_(std::move(work)), ports_(std::move(ports)),
        deadline_(deadline) {}

  BT::PortsList providedPorts() const override { return ports_; }

  Status start(NebulaCtx& ctx, const Done& done) override {
    auto activation = std::make_shared<Activation>();
    activation->done = done;
    WorkContext request{ctx.taskId(), ctx.taskType(), ctx.inputsJson(),
                        CancellationToken(activation->stop)};
    ctx.cancel_work_ = [activation] {
      activation->settled.store(true);
      activation->stop->store(true);
    };
    ctx.onHandoffRequested([flag = activation->stop] { flag->store(true); });
    if (deadline_.count() && !ctx.scheduleTimer(deadline_, [activation] {
          activation->fail("WORK_DEADLINE", "blocking action deadline exceeded");
        })) {
      ctx.fail("WORK_TIMER_UNAVAILABLE", "could not reserve deadline timer");
      return Status::FAILURE;
    }
    // The worker owns the input copy and completion slot, never the node or NebulaCtx.
    auto admission = executor_->trySubmit([activation, request = std::move(request), work = work_] {
      activation->run(work, request);
    });
    if (admission == Admission::Accepted)
      return Status::RUNNING;
    if (admission == Admission::Full)
      ctx.fail("EXECUTOR_FULL", "worker queue is full");
    else
      ctx.fail("EXECUTOR_CLOSED", "executor is closed");
    return Status::FAILURE;
  }

  void halt(NebulaCtx& ctx) override {
    if (ctx.cancel_work_)
      ctx.cancel_work_();
  }

private:
  std::shared_ptr<Executor> executor_;
  BlockingWork work_;
  BT::PortsList ports_;
  std::chrono::milliseconds deadline_;
};
} // namespace detail

namespace {
NebulaActionPtr makeBlockingAction(std::shared_ptr<Executor> executor, BlockingWork work,
                                   BT::PortsList ports, std::chrono::milliseconds deadline) {
  if (!executor || !work || deadline.count() < 0)
    throw std::invalid_argument("invalid blocking action configuration");
  return std::make_shared<detail::BlockingAction>(std::move(executor), std::move(work),
                                                  std::move(ports), deadline);
}
} // namespace

void AdapterBuilder::blocking(std::string name, std::shared_ptr<Executor> executor,
                              BlockingWork work, BT::PortsList ports,
                              std::chrono::milliseconds deadline) {
  action(std::move(name),
         makeBlockingAction(std::move(executor), std::move(work), std::move(ports), deadline));
}

void Engine::registerBlockingAction(const std::string& name, std::shared_ptr<Executor> executor,
                                    BlockingWork work, BT::PortsList ports,
                                    std::chrono::milliseconds deadline) {
  registerAction(
      name, makeBlockingAction(std::move(executor), std::move(work), std::move(ports), deadline));
}

void Engine::setSlowActionThreshold(std::chrono::milliseconds threshold) {
  if (threshold.count() < 0)
    throw std::invalid_argument("negative slow action threshold");
  core_->slow_start_ms.store(static_cast<uint64_t>(threshold.count()));
}

SchedulerStats Engine::schedulerStats() const {
  auto& scheduler = core_->scheduler;
  std::lock_guard<std::mutex> lock(scheduler.mu_);
  SchedulerStats result;
  result.pending_jobs = scheduler.pending_jobs_;
  result.peak_pending_jobs = scheduler.peak_pending_jobs_;
  result.pending_timers = scheduler.timers_.size();
  result.dispatched_jobs = scheduler.dispatched_jobs_;
  result.fired_timers = scheduler.fired_timers_;
  result.rejected_jobs = scheduler.rejected_jobs_;
  result.max_queue_delay_ms = scheduler.max_queue_delay_ms_;
  result.max_timer_lateness_ms = scheduler.max_timer_lateness_ms_;
  result.max_action_start_ms = core_->max_start_ms.load();
  result.slow_starts = core_->slow_starts.load();
  if (scheduler.in_flight_) {
    result.current_job_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                Scheduler::Clock::now() - scheduler.job_start_)
                                .count();
  }
  return result;
}

} // namespace nebulabt
