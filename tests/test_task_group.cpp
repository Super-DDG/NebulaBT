#include <nebulabt/core/engine.hpp>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <thread>

using namespace nebulabt;
using namespace std::chrono_literals;
using S = TaskState;
using C = ChildStatus;

#define CHECK(expr)                                                                                \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      std::cerr << __LINE__ << ": " #expr "\n";                                                    \
      std::exit(1);                                                                                \
    }                                                                                              \
  } while (false)

namespace {
std::string tree(const std::string& body) {
  return R"(<root BTCPP_format="4"><BehaviorTree ID="t">)" + body + "</BehaviorTree></root>";
}
const auto ok = tree("<AlwaysSuccess/>");
const auto fail = tree("<AlwaysFailure/>");
const auto hold = tree(R"(<WaitForSignal key="go"/>)");
void validation() {
  Engine e;
  e.setExternalLoop(true);
  int finished = 0;
  e.onFinished([&](TaskHandle) { ++finished; });
  CHECK(!e.submitGroup({}));
  CHECK(!e.submitGroup({{{"a", ok}, {"a", ok}}}));
  CHECK(!e.submitGroup({{{"a", ok, {"missing"}}}}));
  CHECK(!e.submitGroup({{{"a", ok}, {"b", ok, {"a", "a"}}}}));
  auto cycle = e.submitGroup({{{"root", ok}, {"a", ok, {"b"}}, {"b", ok, {"a"}}}});
  CHECK(!cycle && cycle.error().find("cycle") != std::string::npos);
  CHECK(!e.submitGroup({{{"a", ok}, {"b", "bad xml", {"a"}}}}));
  TaskSpec t;
  t.task_id = "same";
  CHECK(!e.submitGroup({{{"a", ok, {}, t}, {"b", ok, {}, t}}}));
  e.poll();
  CHECK(finished == 0 && e.activeTasks().empty());
}
void diamond() {
  Engine e(std::make_shared<VirtualClock>());
  std::vector<std::string> finished;
  e.onFinished([&](TaskHandle t) { finished.push_back(t.taskId()); });
  auto g = e.submitGroup({{{"join", ok, {"b", "c"}},
                           {"a", ok},
                           {"b", hold, {"a"}},
                           {"c", tree(R"(<WaitForSignal key="other"/>)"), {"a"}}}});
  CHECK(g);
  e.advanceTime(0);
  CHECK(e.activeTasks().size() == 2 && g.results()[0].status == C::Pending);
  CHECK(e.publishSignal("go", true));
  e.advanceTime(0);
  CHECK(g.results()[2].status == C::Succeeded && g.results()[0].status == C::Pending);
  CHECK(g.waitFor(0ms) == S::Running);
  CHECK(e.publishSignal("other", true));
  e.advanceTime(0);
  CHECK(g.state() == S::Succeeded && g.join() == S::Succeeded);
  CHECK(finished.size() == 4 && finished.back() == g.results()[0].task.taskId());
  CHECK(!g.cancel());
}
void policies() {
  Engine e(std::make_shared<VirtualClock>());
  auto g = e.submitGroup({{{"hold", hold}, {"bad", fail}, {"next", ok, {"hold"}}}});
  e.advanceTime(0);
  CHECK(g.state() == S::Failed && e.activeTasks().empty());
  auto r = g.results();
  CHECK(r[0].status == C::Canceled && r[1].status == C::Failed && r[2].status == C::Skipped);
  auto keep = e.submitGroup(
      {{{"bad", fail}, {"child", ok, {"bad"}}, {"last", ok, {"child", "free"}}, {"free", ok}},
       GroupFailurePolicy::ContinueIndependent});
  e.advanceTime(0);
  r = keep.results();
  CHECK(keep.state() == S::Failed && r[1].status == C::Skipped && r[2].status == C::Skipped &&
        r[3].status == C::Succeeded);
  EngineLimits l;
  l.max_active_tasks = 1;
  e.setLimits(l);
  auto reject = e.submitGroup({{{"x", hold}, {"y", ok}}});
  e.advanceTime(0);
  CHECK(reject.state() == S::Failed && reject.results()[1].status == C::Rejected);
  CHECK(!reject.results()[1].reason.empty() && e.activeTasks().empty());
}
void cancelAndJoin() {
  Engine e;
  e.setExternalLoop(true);
  TaskGroup plan{{{"a", hold}, {"b", hold}, {"c", ok}}, GroupFailurePolicy::FailFast, 2};
  auto early = e.submitGroup(plan);
  CHECK(early.cancel());
  e.poll();
  CHECK(early.state() == S::Canceled && early.results()[0].status == C::Skipped);
  for (auto& t : plan.tasks) {
    t.spec.resources = {"arm"};
    t.spec.resource_policy = ResourcePolicy::Queue;
  }
  auto g = e.submitGroup(plan);
  e.poll();
  auto r = g.results();
  CHECK(r[0].task.state() == S::Running && r[1].task.state() == S::Queued &&
        r[2].status == C::Pending);
  CHECK(g.cancel() && !g.cancel());
  CHECK(g.waitFor(0ms) == S::Stopping);
  e.poll();
  CHECK(g.state() == S::Canceled && e.activeTasks().empty());
  r = g.results();
  CHECK(r[0].task.state() == S::Canceled && r[1].task.state() == S::Canceled &&
        r[2].status == C::Skipped);
}
void deadlinesAndCapacity() {
  Engine e(std::make_shared<VirtualClock>());
  TaskSpec timed;
  timed.timeout_ms = 10;
  auto g =
      e.submitGroup({{{"timer", hold, {}, timed}, {"second", ok}, {"dependent", ok, {"timer"}}},
                     GroupFailurePolicy::ContinueIndependent,
                     1});
  e.advanceTime(0);
  CHECK(e.activeTasks().size() == 1 && g.results()[1].status == C::Pending);
  e.advanceTime(10);
  CHECK(g.state() == S::Failed);
  auto r = g.results();
  CHECK(r[0].task.snapshot()["outcome_code"] == "TASK_TIMEOUT");
  CHECK(r[1].status == C::Succeeded && r[2].status == C::Skipped);
  // A group surviving only through its children must still run successors.
  int count = 0;
  e.onFinished([&](TaskHandle) { ++count; });
  CHECK(e.submitGroup({{{"one", ok}, {"two", ok, {"one"}}}}));
  e.advanceTime(0);
  CHECK(count == 2);
}
void shutdown() {
  TaskGroupHandle g;
  {
    Engine e;
    e.setExternalLoop(true);
    g = e.submitGroup({{{"a", hold}, {"b", ok, {"a"}}}});
    e.poll();
  }
  CHECK(g.state() == S::Canceled && g.results()[1].status == C::Skipped);
}
void threaded() {
  Engine e;
  TaskGroup plan;
  plan.max_parallel = 3;
  for (int i = 0; i < 24; ++i)
    plan.tasks.push_back({std::to_string(i), ok, {}, {}});
  auto g = e.submitGroup(plan);
  CHECK(g && g.waitFor(5s) == S::Succeeded);
  for (const auto& r : g.results())
    CHECK(r.task.state() == S::Succeeded);
  auto h = e.submitGroup({{{"a", hold}, {"b", hold}}});
  std::thread cancel([h] { CHECK(h.cancel()); });
  CHECK(h.join() == S::Canceled);
  cancel.join();
  CHECK(e.activeTasks().empty());
}
} // namespace
int main() {
  validation();
  diamond();
  policies();
  cancelAndJoin();
  deadlinesAndCapacity();
  shutdown();
  threaded();
}
