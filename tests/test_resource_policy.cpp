#include <nebulabt/core/engine.hpp>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <thread>

using namespace nebulabt;
using namespace std::chrono_literals;
using S = TaskState;
using M = ResourceMode;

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
const auto hold = tree(R"(<WaitForSignal key="never"/>)");
const auto ok = tree("<AlwaysSuccess/>");
TaskSpec request(std::string id, std::vector<ResourceRequest> needs = {}, int priority = 0) {
  TaskSpec spec;
  spec.task_id = std::move(id);
  spec.priority = priority;
  spec.resource_policy = ResourcePolicy::Queue;
  spec.requests = std::move(needs);
  return spec;
}
void cancel(Engine& e, TaskHandle h) {
  CHECK(h.cancel());
  e.advanceTime(0);
  CHECK(h.state() == S::Canceled);
}

void testModes() {
  Engine e(std::make_shared<VirtualClock>());
  SchedulingOptions policy;
  policy.capacities["gpu"] = 3;
  CHECK(e.configureScheduling(policy));
  CHECK(!e.submitFromText(hold, request("invalid", {{"gpu", M::Capacity, 4}})));
  CHECK(!e.submitFromText(hold, request("zero", {{"gpu", M::Capacity, 0}})));
  CHECK(!e.submitFromText(hold, request("duplicate", {{"gpu"}, {"gpu", M::Shared}})));
  auto a = e.submitFromText(hold, request("a", {{"cam", M::Shared}, {"gpu", M::Capacity, 2}}));
  auto b = e.submitFromText(hold, request("b", {{"cam", M::Shared}, {"gpu", M::Capacity, 1}}));
  e.advanceTime(0);
  CHECK(a.state() == S::Running && b.state() == S::Running);
  CHECK(!e.configureScheduling({}));
  TaskSpec legacy;
  legacy.resources = {"cam"};
  CHECK(!e.submitFromText(hold, legacy));
  auto c = e.submitFromText(hold, request("c", {{"gpu", M::Capacity, 2}}));
  auto d = e.submitFromText(hold, request("d", {{"cam"}}));
  e.advanceTime(0);
  CHECK(c.snapshot()["blocked_by"].size() == 2 && d.snapshot()["blocked_by"].size() == 2);
  CHECK(e.resourceSnapshot()["resources"]["gpu"]["used_units"] == 3);
  cancel(e, b);
  CHECK(c.state() == S::Queued && d.state() == S::Queued);
  cancel(e, a);
  CHECK(c.state() == S::Running && d.state() == S::Running);
  cancel(e, c);
  cancel(e, d);
  CHECK(e.resourceSnapshot()["resources"]["gpu"]["used_units"] == 0);
}

void testOrder(QueueOrder order, bool aging, bool custom, bool oldWins) {
  Engine e(std::make_shared<VirtualClock>());
  SchedulingOptions options;
  options.order = order;
  options.max_running = 1;
  if (aging)
    options.aging_interval_ms = 10;
  if (custom)
    options.priority_for = [&](const TaskSpec& task) {
      (void)e.activeTasks();
      return task.task_id == "old" ? 9 : 1;
    };
  CHECK(e.configureScheduling(options));
  auto holder = e.submitFromText(hold, request("holder"));
  e.advanceTime(0);
  auto oldSpec = request("old");
  oldSpec.deadline_ms = 100;
  auto old = e.submitFromText(hold, oldSpec);
  e.advanceTime(60);
  auto recentSpec = request("recent", {}, 5);
  recentSpec.deadline_ms = 80;
  auto recent = e.submitFromText(hold, recentSpec);
  e.advanceTime(0);
  CHECK(old.snapshot()["waiting_for"][0]["reason"] == "CONCURRENCY_LIMIT");
  if (aging)
    CHECK(old.snapshot()["effective_priority"] == 6);
  cancel(e, holder);
  CHECK(old.state() == (oldWins ? S::Running : S::Queued));
  CHECK(recent.state() == (oldWins ? S::Queued : S::Running));
  CHECK(e.resourceSnapshot()["running"] == 1);
  cancel(e, oldWins ? old : recent);
  CHECK((oldWins ? recent : old).state() == S::Running);
}

void testIsolationAndBypass() {
  Engine e(std::make_shared<VirtualClock>());
  SchedulingOptions options;
  options.reservation = ReservationMode::WorkConserving;
  CHECK(e.configureScheduling(options));
  CHECK(e.setResourceQuarantine("base", true));
  auto both = e.submitFromText(hold, request("both", {{"base"}, {"camera"}}, 5));
  auto photo = e.submitFromText(ok, request("photo", {{"camera"}}));
  e.advanceTime(0);
  CHECK(photo.state() == S::Succeeded && both.state() == S::Queued);
  CHECK(both.snapshot()["waiting_for"][0]["reason"] == "RESOURCE_QUARANTINED");
  CHECK(e.setResourceQuarantine("base", false));
  e.advanceTime(0);
  CHECK(both.state() == S::Running);
  CHECK(e.setResourceQuarantine("base", true));
  CHECK(both.snapshot()["holds_resources"] == true);
  cancel(e, both);
  TaskSpec reject;
  reject.resources = {"base"};
  CHECK(!e.submitFromText(ok, reject));
}

void testPhases() {
  Engine e(std::make_shared<VirtualClock>());
  auto other = e.submitFromText(hold, request("other", {{"arm"}}));
  e.advanceTime(0);
  auto spec = request("pick", {{"base"}});
  spec.resource_phases["pick"] = {{"arm"}};
  spec.resource_phases["idle"] = {};
  auto xml = tree(
      R"(<Sequence><ResourcePhase phase="pick"/><WaitForSignal key="done"/><ResourcePhase phase="idle"/><WaitForSignal key="finish"/></Sequence>)");
  CHECK(!e.submitFromText(xml));
  CHECK(!e.validate(tree(R"(<ReactiveSequence><ResourcePhase phase="pick"/></ReactiveSequence>)"))
             .empty());
  CHECK(
      !e
           .validate(tree(
               R"(<Sequence><ResourcePhase phase="pick"/><Compensable id="x"><AlwaysSuccess/><AlwaysSuccess/></Compensable></Sequence>)"))
           .empty());
  auto job = e.submitFromText(xml, spec);
  CHECK(job);
  e.advanceTime(0);
  CHECK(job.state() == S::Queued && job.snapshot()["phase"] == "pick");
  CHECK(job.snapshot()["blocked_by"][0] == "other");
  auto independent = e.submitFromText(ok, request("move", {{"base"}}));
  e.advanceTime(5);
  CHECK(independent.state() == S::Succeeded);
  cancel(e, other);
  CHECK(job.state() == S::Running && job.snapshot()["holds_resources"] == true);
  CHECK(e.publishSignal("done", true));
  e.advanceTime(0);
  CHECK(job.snapshot()["phase"] == "idle" && job.snapshot()["holds_resources"] == false);
  auto next = e.submitFromText(ok, request("next", {{"arm"}}));
  e.advanceTime(0);
  CHECK(next.state() == S::Succeeded);
  CHECK(e.publishSignal("finish", true));
  e.advanceTime(0);
  CHECK(job.state() == S::Succeeded);
  CHECK(job.snapshot()["durations_ms"]["QUEUED"] == 5);
}

void testDelayDedupAndRecurring() {
  Engine e(std::make_shared<VirtualClock>());
  auto spec = request("later", {{"base"}}, 10);
  spec.delay_ms = 30;
  spec.dedup_key = "order";
  auto later = e.submitFromText(hold, spec);
  spec.task_id = "duplicate";
  CHECK(!e.submitFromText(ok, spec));
  auto fast = e.submitFromText(ok, request("now", {{"base"}}));
  e.advanceTime(29);
  CHECK(fast.state() == S::Succeeded && later.snapshot()["wait_reason"] == "DELAY");
  e.advanceTime(1);
  CHECK(later.state() == S::Running);
  cancel(e, later);
  spec.timeout_ms = 10;
  auto timed = e.submitFromText(hold, spec);
  e.advanceTime(10);
  CHECK(timed.state() == S::Failed);
  e.advanceTime(25);
  CHECK(e.activeTasks().empty());
  int calls = 0;
  auto stop = e.every(10ms, [&] {
    ++calls;
    CHECK(e.submitFromText(ok));
  });
  CHECK(stop && !e.every(0ms, [] {}));
  e.advanceTime(10);
  e.advanceTime(20);
  CHECK(calls == 2);
  stop();
  stop();
  e.advanceTime(200);
  CHECK(calls == 2 && e.activeTasks().empty());
}
void testConcurrentCapacity() {
  Engine e(std::make_shared<VirtualClock>());
  SchedulingOptions options;
  options.capacities["gpu"] = 5;
  options.max_running = 4;
  CHECK(e.configureScheduling(options));
  std::vector<TaskHandle> handles(32);
  std::vector<std::thread> submitters;
  for (int lane = 0; lane < 4; ++lane) {
    submitters.emplace_back([&, lane] {
      for (size_t i = lane; i < handles.size(); i += 4) {
        const auto units = static_cast<uint32_t>(1 + i % 3);
        handles[i] = e.submitFromText(
            hold, request("job" + std::to_string(i), {{"gpu", M::Capacity, units}}, i % 5));
        CHECK(handles[i]);
      }
    });
  }
  for (auto& t : submitters)
    t.join();
  e.advanceTime(0);
  for (size_t remaining = handles.size(); remaining; --remaining) {
    const auto snap = e.resourceSnapshot();
    CHECK(snap["running"] <= 4 && snap["resources"]["gpu"]["used_units"] <= 5);
    auto active = e.activeTasks();
    CHECK(active.size() == remaining);
    auto running = std::find_if(active.begin(), active.end(),
                                [](const auto& h) { return h.state() == S::Running; });
    CHECK(running != active.end());
    cancel(e, *running);
  }
  CHECK(e.resourceSnapshot()["resources"]["gpu"]["used_units"] == 0);
}

void testPhaseContentionAndTimeout() {
  Engine e(std::make_shared<VirtualClock>());
  const auto xml = tree(
      R"(<Sequence><WaitForSignal key="go"/><ResourcePhase phase="swap"/><WaitForSignal key="stop"/></Sequence>)");
  auto first = request("first", {{"base"}});
  first.resource_phases["swap"] = {{"arm"}};
  auto second = request("second", {{"arm"}});
  second.resource_phases["swap"] = {{"base"}};
  auto a = e.submitFromText(xml, first);
  auto b = e.submitFromText(xml, second);
  e.advanceTime(0);
  CHECK(e.publishSignal("go", true));
  e.advanceTime(0);
  CHECK(a.state() == S::Running && b.state() == S::Running);
  CHECK(a.snapshot()["resources"][0] == "arm" && b.snapshot()["resources"][0] == "base");
  cancel(e, b);
  auto timed = request("timeout", {{"base"}});
  timed.resource_phases["swap"] = {{"arm"}};
  timed.timeout_ms = 10;
  auto t = e.submitFromText(xml, timed);
  e.advanceTime(0);
  CHECK(t.state() == S::Queued);
  e.advanceTime(10);
  CHECK(t.state() == S::Failed && t.snapshot()["outcome_code"] == "TASK_TIMEOUT");
  CHECK(e.resourceSnapshot()["resources"]["arm"]["waiters"].empty());
  cancel(e, a);
  CHECK(e.resourceSnapshot()["resources"].empty());
}

} // namespace
int main() {
  testConcurrentCapacity();
  testPhaseContentionAndTimeout();
  testModes();
  testOrder(QueueOrder::Fifo, false, false, true);
  testOrder(QueueOrder::Priority, false, false, false);
  testOrder(QueueOrder::Priority, true, false, true);
  testOrder(QueueOrder::Priority, false, true, true);
  testOrder(QueueOrder::EarliestDeadline, false, false, true);
  testIsolationAndBypass();
  testPhases();
  testDelayDedupAndRecurring();
}
