#include "nebulabt/core/scheduler.hpp"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <stdexcept>

namespace nebulabt {

namespace {
uint64_t deadlineAfter(uint64_t now, std::chrono::milliseconds delay) {
  const auto ms = static_cast<uint64_t>(std::max<int64_t>(0, delay.count()));
  return now + std::min(ms, std::numeric_limits<uint64_t>::max() - now);
}
} // namespace

Scheduler::~Scheduler() {
  stop();
}

void Scheduler::setVirtualClock(std::shared_ptr<VirtualClock> clock) {
  std::lock_guard<std::mutex> lk(mu_);
  vclock_ = std::move(clock);
}

void Scheduler::start() {
  std::lock_guard<std::mutex> lk(mu_);
  if (!stopped_) return;
  stopped_ = false;
  draining_ = false;
  thread_ = std::thread(&Scheduler::loop, this);
  running_.store(true);
}

void Scheduler::stop() {
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (stopped_) return;
    stopped_ = true;
  }
  cv_.notify_all();
  if (thread_.joinable()) thread_.join();

  std::deque<QueuedJob> abandonedJobs;
  TimerQueue abandonedTimers;
  {
    std::lock_guard<std::mutex> lk(mu_);
    abandonedJobs.swap(jobs_);
    abandonedTimers.swap(timers_);
    timer_index_.clear();
    pending_jobs_ = 0;
  }
  running_.store(false);
}

void Scheduler::setLimits(size_t max_jobs, size_t max_timers) {
  std::lock_guard<std::mutex> lk(mu_);
  max_jobs_ = max_jobs;
  max_timers_ = max_timers;
}

bool Scheduler::post(Job job) {
  return enqueue(std::move(job), true);
}

bool Scheduler::postInternal(Job job) {
  return enqueue(std::move(job), false);
}

bool Scheduler::admitLocked(size_t jobs, size_t timers) {
  const auto exceeds = [](size_t current, size_t extra, size_t limit) {
    return limit && extra && (current >= limit || extra > limit - current);
  };
  if (stopped_ || draining_ || exceeds(pending_jobs_, jobs, max_jobs_) ||
      exceeds(timers_.size(), timers, max_timers_)) {
    rejected_jobs_ += jobs;
    return false;
  }
  return true;
}

bool Scheduler::postBatch(std::vector<Job> batch) {
  if (batch.empty()) return true;
  bool wake;
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (!admitLocked(batch.size(), 0)) return false;
    wake = needsWakeLocked();
    const auto offset = jobs_.size();
    if (batch.size() > jobs_.max_size() - offset) throw std::length_error("batch too large");
    // Allocate before moving any callback. std::function move assignment is noexcept.
    const auto now = Clock::now();
    jobs_.resize(offset + batch.size(), QueuedJob{{}, true, now});
    for (size_t i = 0; i < batch.size(); ++i)
      jobs_[offset + i].job = std::move(batch[i]);
    pending_jobs_ += batch.size();
    peak_pending_jobs_ = std::max(peak_pending_jobs_, pending_jobs_);
  }
  if (wake) cv_.notify_all();
  return true;
}

bool Scheduler::enqueue(Job job, bool counted) {
  bool wake;
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (!admitLocked(counted ? 1 : 0, 0)) return false;
    wake = needsWakeLocked();
    jobs_.push_back({std::move(job), counted});
    if (counted) ++pending_jobs_;
    peak_pending_jobs_ = std::max(peak_pending_jobs_, pending_jobs_);
  }
  if (wake) cv_.notify_all();
  return true;
}

uint64_t Scheduler::nowLocked() const {
  if (vclock_) return vclock_->nowMs();
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
      Clock::now().time_since_epoch()).count());
}

uint64_t Scheduler::nowMs() {
  std::lock_guard<std::mutex> lk(mu_);
  return nowLocked();
}

Scheduler::TimerId Scheduler::insertTimer(TimerSpec timer) {
  if (timer.repeat && timer.delay.count() <= 0) {
    timer.delay = std::chrono::milliseconds(1);
  }
  const auto id = ++timer_seq_;
  const auto deadline = deadlineAfter(nowLocked(), timer.delay);
  auto it = timers_.emplace(std::make_pair(deadline, id), std::move(timer)).first;
  timer_index_.emplace(id, it);
  return id;
}

bool Scheduler::postTask(Job job, std::vector<TimerSpec> timers,
                         std::vector<TimerId>& timerIds) {
  timerIds.reserve(timers.size());
  bool wake;
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (!admitLocked(1, timers.size())) return false;
    wake = needsWakeLocked();
    for (auto& timer : timers) timerIds.push_back(insertTimer(std::move(timer)));
    jobs_.push_back({std::move(job), true});
    ++pending_jobs_;
    peak_pending_jobs_ = std::max(peak_pending_jobs_, pending_jobs_);
  }
  if (wake) cv_.notify_all();
  return true;
}

bool Scheduler::callLater(std::chrono::milliseconds delay, Job job) {
  return schedule({delay, std::move(job)}) != 0;
}

Scheduler::TimerId Scheduler::schedule(TimerSpec timer) {
  TimerId id;
  bool wake;
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (stopped_ || draining_ || (max_timers_ && timers_.size() >= max_timers_)) {
      return 0;
    }
    id = insertTimer(std::move(timer));
    wake = needsWakeLocked() && timers_.begin()->first.second == id;
  }
  if (wake) cv_.notify_all();
  return id;
}

void Scheduler::cancelTimer(TimerId id) {
  TimerQueue::node_type canceled;
  bool wake;
  {
    std::lock_guard<std::mutex> lk(mu_);
    const auto it = timer_index_.find(id);
    if (it == timer_index_.end()) return;
    wake = it->second == timers_.begin();
    canceled = timers_.extract(it->second);
    timer_index_.erase(it);
  }
  if (wake) cv_.notify_all();
}

bool Scheduler::idleLocked() const {
  return jobs_.empty() && !in_flight_ &&
         (timers_.empty() || timers_.begin()->first.first > nowLocked());
}

bool Scheduler::advanceVirtualTime(uint64_t ms) {
  std::unique_lock<std::mutex> lk(mu_);
  if (!vclock_) return false;
  if (!manual_ && std::this_thread::get_id() == loop_tid_) return false;
  if (manual_) {
    // 无自带线程:不能等 idle(唯一执行者就是调用线程自身)。两相推进
    // 就地完成——先排空推进前积压作业,再推进虚拟时间并物化到期定时器
    if (stopped_ || draining_ || in_flight_ ||
        (manual_exec_tid_ != std::thread::id{} && manual_exec_tid_ != std::this_thread::get_id()))
      return false;
    runReady(lk);
    vclock_->advance(ms);
    cv_.notify_all();
    runReady(lk);
    return !stopped_ && !draining_;
  }
  const auto ready = [&] { return stopped_ || draining_ || idleLocked(); };
  cv_.wait(lk, ready);
  if (stopped_ || draining_) return false;
  vclock_->advance(ms);
  cv_.notify_all();
  cv_.wait(lk, ready);
  return !stopped_ && !draining_;
}

void Scheduler::drainAndStop() {
  TimerQueue abandonedTimers;
  {
    std::unique_lock<std::mutex> lk(mu_);
    if (stopped_) return;
    draining_ = true;
    abandonedTimers.swap(timers_);
    timer_index_.clear();
    cv_.notify_all();
    if (manual_) {
      // 无自带线程:剩余收尾作业在调用线程就地执行
      runReady(lk);
    } else {
      cv_.wait(lk, [&] { return jobs_.empty() && !in_flight_; });
    }
    stopped_ = true;
  }
  cv_.notify_all();
  if (thread_.joinable()) thread_.join();
  running_.store(false);
}

void Scheduler::setManualMode(bool enable) {
  if (!enable) {
    // 单向开关:交还线程模式不做(清空队列/重启线程的语义有歧义);
    // 显式拒绝而不是静默吞掉
    if (manual_) {
      std::fprintf(stderr,
                   "[nebulabt] setManualMode(false) ignored: manual mode is a "
                   "one-way switch; destroy this Engine and create a new one\n");
    }
    return;
  }
  std::thread worker;
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (enable == manual_) return;
    manual_ = enable;
    if (enable && !stopped_) {
      // 停掉自带线程,队列与定时器原样保留,改由 poll() 驱动
      stopped_ = true;
      cv_.notify_all();
      worker = std::move(thread_);
    }
  }
  // 必须先 join(stopped_ 保持 true)再恢复 stopped_=false——持锁翻转会让
  // 工作线程错过停止标志,join 永久阻塞。窗口内 post 被拒:文档要求在
  // submit 之前切换
  if (worker.joinable()) worker.join();
  {
    std::lock_guard<std::mutex> lk(mu_);
    stopped_ = false;
    draining_ = false;
    running_.store(true);
  }
}

size_t Scheduler::poll() {
  std::unique_lock<std::mutex> lk(mu_);
  if (!manual_ || stopped_ || draining_ || in_flight_) return 0;
  const size_t executed = runReady(lk);
  cv_.notify_all();
  return executed;
}

FrameStats Scheduler::advanceFrame(uint64_t delta_ms, FrameBudget budget) {
  if (!budget.max_jobs || budget.wall_time.count() < 0)
    throw std::invalid_argument("invalid frame budget");
  const auto start = Clock::now();
  std::unique_lock<std::mutex> lk(mu_);
  if (!manual_ || !vclock_ || stopped_ || draining_ || in_flight_ ||
      (manual_exec_tid_ != std::thread::id{} && manual_exec_tid_ != std::this_thread::get_id()))
    throw std::logic_error("advanceFrame requires the virtual external loop owner");
  if (delta_ms > std::numeric_limits<uint64_t>::max() - vclock_->nowMs())
    throw std::overflow_error("game time overflow");
  vclock_->advance(delta_ms);
  FrameStats result;
  result.game_ms = vclock_->nowMs();
  result.jobs = runReady(lk, &budget, start);
  result.ready_remaining = !idleLocked();
  result.elapsed = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start);
  cv_.notify_all();
  return result;
}

bool Scheduler::takeReady(Job& job, bool& lastWasTimer, uint64_t now) {
  auto timer = timers_.begin();
  if (timer != timers_.end() && timer->first.first <= now &&
      (!lastWasTimer || jobs_.empty())) {
    max_timer_lateness_ms_ = std::max(max_timer_lateness_ms_, now - timer->first.first);
    ++fired_timers_;
    lastWasTimer = true;
    const auto id = timer->first.second;
    if (timer->second.repeat) {
      job = timer->second.job;
      auto entry = timers_.extract(timer);
      entry.key().first = deadlineAfter(now, entry.mapped().delay);
      timer_index_.at(id) = timers_.insert(std::move(entry)).position;
    } else {
      job = std::move(timer->second.job);
      timer_index_.erase(id);
      timers_.erase(timer);
    }
  } else if (!jobs_.empty()) {
    ++dispatched_jobs_;
    lastWasTimer = false;
    const auto delay = std::chrono::duration_cast<std::chrono::milliseconds>(
        Clock::now() - jobs_.front().enqueued);
    max_queue_delay_ms_ = std::max(max_queue_delay_ms_, static_cast<uint64_t>(delay.count()));
    job = std::move(jobs_.front().job);
    if (jobs_.front().counted) --pending_jobs_;
    jobs_.pop_front();
  } else {
    return false;
  }
  return true;
}

size_t Scheduler::runReady(std::unique_lock<std::mutex>& lk, const FrameBudget* budget,
                           Clock::time_point start) {
  // 手动模式单执行者绑定:首个进入的线程(宿主事件循环线程)成为唯一
  // 执行者,其他线程(如析构线程与 poll 并发)拒绝执行——否则两个线程
  // 同时跑作业,破坏引擎依赖的串行 tick 模型
  if (manual_) {
    if (manual_exec_tid_ == std::thread::id{}) {
      manual_exec_tid_ = std::this_thread::get_id();
    } else if (manual_exec_tid_ != std::this_thread::get_id()) {
      if (!exec_refused_warned_.exchange(true)) {
        std::fprintf(stderr,
                     "[nebulabt] Scheduler poll/advance from a second thread "
                     "refused: manual mode is bound to the first polling thread\n");
      }
      return 0;
    }
  }
  size_t executed = 0;
  // Preserve alternation across frames even with a single job per frame.
  bool unboundedLastTimer = false;
  auto& lastWasTimer = budget ? manual_last_timer_ : unboundedLastTimer;
  // Leave room for one more job of the largest cost observed this frame.
  // Never carry an outlier into the next frame or suppress its first job.
  const bool timed = budget && budget->wall_time.count() > 0;
  std::chrono::microseconds reserve{};
  while (true) {
    if (budget && executed >= budget->max_jobs) break;
    if (timed) {
      const auto now = Clock::now();
      if (executed) {
        reserve = std::max(reserve,
            std::chrono::duration_cast<std::chrono::microseconds>(now - job_start_));
      }
      if (std::chrono::duration_cast<std::chrono::microseconds>(now - start) >=
          budget->wall_time - reserve) break;
    }
    Job job;
    const auto now = nowLocked();
    if (!takeReady(job, lastWasTimer, now)) break;

    job_start_ = Clock::now();
    in_flight_ = true;
    lk.unlock();
    runGuarded(job);
    job = nullptr;
    lk.lock();
    in_flight_ = false;
    ++executed;
  }
  return executed;
}

void Scheduler::loop() {
  std::unique_lock<std::mutex> lk(mu_);
  loop_tid_ = std::this_thread::get_id();
  bool lastWasTimer = false;
  while (!stopped_) {
    Job job;
    const auto now = nowLocked();
    if (!takeReady(job, lastWasTimer, now)) {
      const auto timer = timers_.begin();
      if (vclock_ || timer == timers_.end()) {
        cv_.wait(lk);
      } else {
        const auto next = timer->first.first;
        const auto wait_ms = std::min<uint64_t>(next - now, 86400000);
        cv_.wait_for(lk, std::chrono::milliseconds(wait_ms));
      }
      continue;
    }

    job_start_ = Clock::now();
    in_flight_ = true;
    lk.unlock();
    runGuarded(job);
    job = nullptr;
    lk.lock();
    in_flight_ = false;
    // Only drain and virtual-clock waiters depend on the idle transition.
    if ((draining_ || vclock_) && jobs_.empty()) cv_.notify_all();
  }
  loop_tid_ = {};
}

void Scheduler::runGuarded(const Job& job) {
  try {
    if (job) job();
  } catch (const std::exception& e) {
    std::fprintf(stderr, "[nebulabt] Scheduler job exception: %s\n", e.what());
  } catch (...) {
    std::fprintf(stderr, "[nebulabt] Scheduler job unknown exception\n");
  }
}

} // namespace nebulabt
