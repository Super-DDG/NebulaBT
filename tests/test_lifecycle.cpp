#include <nebulabt/core/engine.hpp>
#include <atomic>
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
  return R"(<root BTCPP_format="4"><BehaviorTree ID="test">)" + body + "</BehaviorTree></root>";
}
const auto ready = tree(R"(<WaitForSignal key="ready" equals="true"/>)");
const auto ok = tree("<AlwaysSuccess/>");

TaskSpec queued(std::string id, int priority, std::vector<std::string> resources) {
  TaskSpec s;
  s.task_id = std::move(id);
  s.resource_policy = ResourcePolicy::Queue;
  s.priority = priority;
  s.resources = std::move(resources);
  return s;
}

void testReservationChain() {
  Engine e(std::make_shared<VirtualClock>());
  auto a = e.submitFromText(ready, queued("A", 0, {"base"}));
  e.advanceTime(0);
  auto b = e.submitFromText(ok, queued("B", 5, {"base", "camera"}));
  auto c = e.submitFromText(ok, queued("C", 1, {"camera"}));
  auto x = e.submitFromText(ok, queued("X", 1, {"audio"}));
  e.advanceTime(13);
  auto handles = e.activeTasks();
  CHECK(handles.size() == 3 && handles.front().taskId() == "A" && handles.back().taskId() == "C");
  CHECK(a.snapshot()["wait_reason"] == "SIGNAL");
  CHECK(a.snapshot()["waiting_signals"].at(0) == "ready");
  auto bs = b.snapshot();
  CHECK(bs["blocked_by"].at(0) == "A");
  CHECK(bs["waiting_for"].at(0)["reason"] == "RESOURCE_HELD");
  auto cs = c.explain();
  CHECK(cs["waiting_for"].at(0)["resource"] == "camera");
  CHECK(cs["waiting_for"].at(0)["reason"] == "RESOURCE_RESERVED");
  CHECK(cs["blocked_by"].at(0) == "B");
  CHECK(cs["durations_ms"]["QUEUED"] == 13);
  CHECK(x.snapshot()["outcome_code"] == "SUCCESS");
  CHECK(e.publishSignal("ready", true));
  e.advanceTime(0);
  CHECK(e.activeTasks().empty());
  CHECK(b.state() == TaskState::Succeeded && c.state() == TaskState::Succeeded);
  auto final = a.snapshot();
  CHECK(final["elapsed_ms"] == 13 && final["durations_ms"]["RUNNING"] == 13);
  CHECK(final["waiting_signals"].empty() && !final["holds_resources"].get<bool>());
  auto again = e.submitFromText(ok, queued("A", 0, {"base"}));
  e.advanceTime(100);
  CHECK(again.state() == TaskState::Succeeded && a.snapshot() == final);
}

void testObserverAndOutcomes() {
  std::vector<TaskTransition> events;
  Engine e(std::make_shared<VirtualClock>());
  e.onStateChanged([&](const TaskTransition& edge) {
    events.push_back(edge);
    auto active = e.activeTasks();
    if (edge.to == TaskState::Running) {
      CHECK(active.at(0).snapshot()["state"] == "RUNNING");
      throw std::runtime_error("observer error");
    }
    CHECK(active.empty());
  });
  auto a = e.submitFromText(ready);
  e.advanceTime(21);
  CHECK(a.cancel());
  e.advanceTime(0);
  CHECK(events.size() == 2 && events[0].from == TaskState::Queued &&
        events[1].to == TaskState::Canceled);
  CHECK(events[1].elapsed_ms == 21 && events[1].task_id == a.taskId());
  CHECK(a.snapshot()["outcome_code"] == "CANCEL_REQUESTED");
  e.onStateChanged({});
  auto fail = e.submitFromText(tree("<AlwaysFailure/>"));
  TaskSpec timed;
  timed.timeout_ms = 7;
  auto timeout = e.submitFromText(ready, timed);
  e.advanceTime(7);
  CHECK(events.size() == 2 && fail.snapshot()["outcome_code"] == "TREE_FAILURE");
  CHECK(timeout.snapshot()["outcome_code"] == "TASK_TIMEOUT");
  CHECK(timeout.snapshot()["source"] == "TEXT");
  CHECK(TaskHandle{}.snapshot().is_null());
}

void testConcurrentSnapshots() {
  Engine e;
  auto task = e.submitFromText(ready);
  CHECK(task);
  std::atomic<bool> start{false};
  std::thread reader([&] {
    for (int i = 0; i < 100; ++i) {
      auto s = task.snapshot();
      start.store(true);
      uint64_t sum = 0;
      for (const auto& ms : s.at("durations_ms"))
        sum += ms.get<uint64_t>();
      CHECK(sum == s.at("elapsed_ms"));
    }
  });
  while (!start.load())
    std::this_thread::yield();
  CHECK(e.publishSignal("ready", true));
  reader.join();
  CHECK(task.waitFor(5s) == TaskState::Succeeded);
}
} // namespace
int main() {
  testReservationChain();
  testObserverAndOutcomes();
  testConcurrentSnapshots();
}
