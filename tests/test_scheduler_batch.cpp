#include <nebulabt/core/engine.hpp>
#include <nebulabt/core/scheduler.hpp>
#include <cstdlib>
#include <iostream>
#include <future>
#include <thread>
#include <vector>
using namespace nebulabt;
using namespace std::chrono_literals;
#define CHECK(x)                                                                                   \
  do {                                                                                             \
    if (!(x)) {                                                                                    \
      std::cerr << __LINE__ << " " << #x << std::endl;                                             \
      std::abort();                                                                                \
    }                                                                                              \
  } while (false)
namespace {
void admission() {
  Scheduler s;
  CHECK(!s.postBatch({[] {}}));
  s.setVirtualClock(std::make_shared<VirtualClock>());
  s.setManualMode();
  s.setLimits(3, 2);
  std::vector<int> sequence;
  auto record = [&](int id) { return [&, id] { sequence.push_back(id); }; };
  CHECK(s.post(record(1)));
  CHECK(!s.postBatch({record(-1), record(-2), record(-3)}));
  CHECK(s.postBatch({record(2), record(3)}));
  CHECK(!s.post(record(-4)));
  CHECK(s.callLater(0ms, record(4)));
  CHECK(s.callLater(0ms, record(5)));
  CHECK(!s.callLater(0ms, record(-5)));
  s.setLimits(1, 1);
  CHECK(!s.postBatch({record(-6)}));
  for (int i = 0; i < 5; ++i)
    CHECK(s.advanceFrame(0, {1, 0us}).jobs == 1);
  CHECK((sequence == std::vector<int>{4, 1, 5, 2, 3}));
  CHECK(s.postBatch({record(6)}));
  CHECK(s.poll() == 1);
  CHECK(sequence.back() == 6);
  s.stop();
}
void producers() {
  Scheduler s;
  s.setVirtualClock(std::make_shared<VirtualClock>());
  s.start();
  std::vector<int> seen;
  std::vector<std::thread> threads;
  for (int p = 0; p < 4; ++p)
    threads.emplace_back([&, p] {
      for (int i = 0; i < 250; ++i) {
        std::vector<Scheduler::Job> jobs;
        for (int j = 0; j < 16; ++j)
          jobs.emplace_back([&, id = p * 4000 + i * 16 + j] { seen.push_back(id); });
        CHECK(s.postBatch(std::move(jobs)));
      }
    });
  for (auto& t : threads)
    t.join();
  CHECK(s.advanceVirtualTime(0));
  s.drainAndStop();
  CHECK(seen.size() == 16000);
  int next[4] = {0, 4000, 8000, 12000};
  for (size_t i = 0; i < seen.size(); ++i) {
    CHECK(seen[i] == next[seen[i] / 4000]++);
    if (i % 16)
      CHECK(seen[i] == seen[i - 1] + 1);
  }
}
void earlierTimer() {
  std::promise<void> fired;
  auto ready = fired.get_future();
  Scheduler s;
  s.start();
  auto later = s.schedule({60s, [] { std::abort(); }});
  CHECK(later);
  CHECK(s.callLater(1ms, [&] { fired.set_value(); }));
  CHECK(ready.wait_for(5s) == std::future_status::ready);
  s.cancelTimer(later);
  s.drainAndStop();
}
struct Delayed final : NebulaAction {
  BT::PortsList providedPorts() const override { return {}; }
  BT::NodeStatus start(NebulaCtx& ctx, const Done& done) override {
    CHECK(ctx.scheduleTimer(10ms, [] { std::abort(); }));
    CHECK(ctx.scheduleTimer(20ms, [done] { done(BT::NodeStatus::SUCCESS, {}); }));
    return BT::NodeStatus::RUNNING;
  }
};
void timerIsolation() {
  Engine e(std::make_shared<VirtualClock>());
  e.setExternalLoop();
  e.setLogger([](LogLevel, const std::string&) {});
  e.registerAction("Delayed", std::make_shared<Delayed>());
  e.prepareTemplate(
      "timer", R"(<root BTCPP_format="4"><BehaviorTree ID="T"><Delayed/></BehaviorTree></root>)");
  std::vector<TaskHandle> tasks;
  for (int i = 0; i < 1000; ++i) {
    TaskSpec spec;
    spec.task_id = "t" + std::to_string(i);
    tasks.push_back(e.submitTemplate("timer", spec));
    CHECK(tasks.back());
  }
  e.poll();
  CHECK(e.schedulerStats().pending_timers == 1000);
  for (size_t i = 0; i < tasks.size(); i += 2)
    CHECK(tasks[i].cancel());
  e.poll();
  CHECK(e.schedulerStats().pending_timers == 500);
  e.advanceTime(20);
  for (size_t i = 0; i < tasks.size(); ++i)
    CHECK(tasks[i].state() == (i % 2 ? TaskState::Succeeded : TaskState::Canceled));
  CHECK(e.schedulerStats().pending_timers == 0);
  CHECK(e.schedulerStats().fired_timers == 500);
}
void metrics() {
  Engine engine(std::make_shared<VirtualClock>());
  engine.setExternalLoop();
  engine.setLogger([](LogLevel, const std::string&) {});
  EngineLimits limits;
  limits.max_pending_jobs = 1;
  engine.setLimits(limits);
  engine.prepareTemplate(
      "ok",
      R"(<root BTCPP_format="4"><BehaviorTree ID="T"><AlwaysSuccess/></BehaviorTree></root>)");
  TaskSpec spec;
  spec.timeout_ms = 500;
  auto first = engine.submitTemplate("ok", spec);
  CHECK(first);
  CHECK(!engine.submitTemplate("ok", spec));
  auto busy = engine.schedulerStats();
  CHECK(busy.pending_jobs == 1 && busy.pending_timers == 1 && busy.rejected_jobs == 1);
  engine.poll();
  CHECK(first.state() == TaskState::Succeeded);
  auto idle = engine.schedulerStats();
  CHECK(idle.pending_jobs == 0 && idle.pending_timers == 0);
  CHECK(idle.peak_pending_jobs == 1 && idle.dispatched_jobs >= 1 && !idle.fired_timers);
  CHECK(engine.submitTemplate("ok"));
  engine.poll();
}
} // namespace
int main() {
  admission();
  producers();
  earlierTimer();
  timerIsolation();
  metrics();
}
