#include <nebulabt/testkit/manual_executor.hpp>
#include <nebulabt/core/engine.hpp>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace nebulabt;
using namespace std::chrono_literals;

#define CHECK(expr)                                                                                \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      std::cerr << __LINE__ << ": " #expr "\n";                                                    \
      std::exit(1);                                                                                \
    }                                                                                              \
  } while (false)

namespace {
std::string tree(const std::string& body) {
  return R"(<root BTCPP_format="4"><BehaviorTree ID="T">)" + body + "</BehaviorTree></root>";
}
const auto work = tree("<Work/>");
const auto instant = tree("<AlwaysSuccess/>");

template <class Predicate> void eventually(Predicate ready) {
  const auto deadline = std::chrono::steady_clock::now() + 10s;
  while (!ready()) {
    CHECK(std::chrono::steady_clock::now() < deadline);
    std::this_thread::sleep_for(1ms);
  }
}

void expectFailure(const TaskHandle& task, const std::string& code) {
  CHECK(task && task.waitFor(10s) == TaskState::Failed);
  const auto errors = task.failures();
  CHECK(!errors.empty() && errors.front().code == code);
}

void testManualAndTimerAdmission() {
  auto executor = std::make_shared<testkit::ManualExecutor>();
  int calls = 0;
  Engine engine(std::make_shared<VirtualClock>());
  engine.setExternalLoop();
  EngineLimits limits;
  limits.max_pending_timers = 1;
  engine.setLimits(limits);
  engine.registerBlockingAction(
      "Work", executor,
      [&](const WorkContext&) {
        ++calls;
        return WorkResult{};
      },
      {}, 10ms);
  auto timed = engine.submitFromText(work);
  engine.poll();
  auto rejected = engine.submitFromText(work);
  engine.poll();
  expectFailure(rejected, "WORK_TIMER_UNAVAILABLE");
  engine.advanceTime(14);
  expectFailure(timed, "WORK_DEADLINE");
  CHECK(engine.schedulerStats().max_timer_lateness_ms >= 4);
  CHECK(executor->runNext() && !executor->runNext() && calls == 0);
  auto ok = engine.submitFromText(work);
  engine.poll();
  CHECK(executor->runNext());
  engine.poll();
  CHECK(ok.state() == TaskState::Succeeded && calls == 1);
}

void testIsolationAndBackpressure() {
  std::atomic<bool> entered{false}, release{false};
  std::atomic<int> started{0};
  auto pool = std::make_shared<ThreadPoolExecutor>(1, 1);
  Engine engine;
  engine.registerBlockingAction("Work", pool, [&](const WorkContext& job) {
    ++started;
    entered.store(true);
    eventually([&] { return release.load() || job.cancellation.stopRequested(); });
    return WorkResult{};
  });
  auto a = engine.submitFromText(work);
  eventually([&] { return entered.load(); });
  auto b = engine.submitFromText(work);
  eventually([&] { return pool->stats().queued == 1; });
  expectFailure(engine.submitFromText(work), "EXECUTOR_FULL");
  CHECK(engine.submitFromText(instant).waitFor(10s) == TaskState::Succeeded);
  CHECK(a.state() == TaskState::Running && b.state() == TaskState::Running);
  CHECK(b.cancel() && b.waitFor(10s) == TaskState::Canceled);
  pool->close();
  expectFailure(engine.submitFromText(work), "EXECUTOR_CLOSED");
  release.store(true);
  CHECK(a.waitFor(10s) == TaskState::Succeeded);
  eventually([&] { return pool->stats().completed == 2; });
  const auto s = pool->stats();
  CHECK(started.load() == 1 && s.rejected == 2 && s.accepted == 2 && s.closed);
}

void testDeadlineAndLateResult() {
  std::atomic<bool> entered{false}, stopped{false}, release{false};
  auto pool = std::make_shared<ThreadPoolExecutor>(1, 2);
  Engine e(std::make_shared<VirtualClock>());
  e.registerBlockingAction(
      "Work", pool,
      [&](const WorkContext& request) {
        entered.store(true);
        eventually([&] { return request.cancellation.stopRequested(); });
        stopped.store(true);
        eventually([&] { return release.load(); });
        return WorkResult{};
      },
      {}, 20ms);
  TaskSpec s;
  s.task_id = "reused";
  auto first = e.submitFromText(work, s);
  eventually([&] { return entered.load(); });
  auto queued = e.submitFromText(work);
  e.advanceTime(19);
  CHECK(first.state() == TaskState::Running && queued.state() == TaskState::Running);
  e.advanceTime(1);
  expectFailure(first, "WORK_DEADLINE");
  expectFailure(queued, "WORK_DEADLINE");
  eventually([&] { return stopped.load(); });
  const auto final = first.snapshot();
  auto replacement = e.submitFromText(instant, s);
  e.advanceTime(0);
  CHECK(replacement.state() == TaskState::Succeeded);
  release.store(true);
  eventually([&] { return pool->stats().completed == 2; });
  CHECK(first.snapshot() == final && replacement.failures().empty());
}

void testShutdownAndCancel() {
  std::atomic<int> entered{0}, stopped{0};
  auto pool = std::make_shared<ThreadPoolExecutor>(1, 3);
  TaskHandle outstanding;
  {
    Engine engine;
    engine.registerBlockingAction("Work", pool, [&](const WorkContext& request) {
      ++entered;
      eventually([&] { return request.cancellation.stopRequested(); });
      ++stopped;
      return WorkResult{};
    });
    auto a = engine.submitFromText(work);
    eventually([&] { return entered.load() == 1; });
    CHECK(a.cancel() && a.waitFor(10s) == TaskState::Canceled);
    eventually([&] { return stopped.load() == 1; });
    outstanding = engine.submitFromText(work);
    eventually([&] { return entered.load() == 2; });
  }
  eventually([&] { return stopped.load() == 2; });
  CHECK(outstanding.state() == TaskState::Canceled);
}

void testResultsAndExceptions() {
  auto pool = std::make_shared<ThreadPoolExecutor>(1, 4);
  Engine engine;
  engine.registerBlockingAction("Throw", pool, [](const WorkContext&) -> WorkResult {
    throw std::runtime_error("worker fault");
  });
  expectFailure(engine.submitFromText(tree("<Throw/>")), "WORK_EXCEPTION");
  engine.registerBlockingAction(
      "Work", pool,
      [](const WorkContext& w) {
        CHECK(w.inputs.at("input") == "abc" && !w.task_id.empty());
        return WorkResult{BT::NodeStatus::SUCCESS, {{"output", 42}}};
      },
      {BT::InputPort<std::string>("input"), BT::OutputPort<int>("output")});
  auto task = engine.submitFromText(tree(R"(<Work input="abc" output="{answer}"/>)"));
  CHECK(task.waitFor(10s) == TaskState::Succeeded);
  CHECK(task.explain(true)["blackboard"]["answer"] == 42);
}

void testDrainAndRawException() {
  std::atomic<bool> ran{false};
  {
    ThreadPoolExecutor pool(1, 2);
    CHECK(pool.trySubmit([] { throw 1; }) == Admission::Accepted);
    eventually([&] { return pool.stats().exceptions == 1; });
    CHECK(pool.trySubmit([&] { ran.store(true); }) == Admission::Accepted);
  }
  CHECK(ran.load());
}

class InlineGate final : public NebulaAction {
public:
  std::atomic<bool> entered{false}, release{false};
  BT::PortsList providedPorts() const override { return {}; }
  BT::NodeStatus start(NebulaCtx&, const Done&) override {
    entered.store(true);
    eventually([&] { return release.load(); });
    return BT::NodeStatus::SUCCESS;
  }
};

void testSchedulerHealth() {
  auto gate = std::make_shared<InlineGate>();
  Engine e;
  e.setSlowActionThreshold(1ms);
  e.registerAction("Gate", gate);
  auto first = e.submitFromText(tree("<Gate/>"));
  eventually([&] { return gate->entered.load(); });
  auto other = e.submitFromText(instant);
  std::this_thread::sleep_for(5ms);
  CHECK(e.schedulerStats().current_job_ms >= 1);
  gate->release.store(true);
  CHECK(first.waitFor(10s) == TaskState::Succeeded && other.waitFor(10s) == TaskState::Succeeded);
  const auto stats = e.schedulerStats();
  CHECK(stats.slow_starts == 1 && stats.max_action_start_ms >= 1 && stats.max_queue_delay_ms >= 1);
}
} // namespace

int main() {
  testManualAndTimerAdmission();
  testIsolationAndBackpressure();
  testDeadlineAndLateResult();
  testShutdownAndCancel();
  testResultsAndExceptions();
  testDrainAndRawException();
  testSchedulerHealth();
}
