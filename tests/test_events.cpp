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
void commands() {
  Engine e(std::make_shared<VirtualClock>());
  EngineLimits limits;
  limits.fallback_tick_ms = 0;
  e.setLimits(limits);
  auto old = e.sendCommand("move");
  CHECK(old);
  auto commands = e.subscribe("move", EventKind::Command);
  auto task = e.submitFromText(tree(
      R"(<Sequence><SendCommand topic="move" command_id="{cid}"/><WaitForAck command_id="{cid}"/></Sequence>)"));
  e.advanceTime(0);
  CHECK(task && task.snapshot()["wait_reason"] == "EVENT");
  auto record = e.readEvent(commands);
  CHECK(record.event && record.event->correlation_id != *old);
  auto id = record.event->correlation_id;
  CHECK(e.acknowledge(*old));
  CHECK(!e.acknowledge(*old));
  CHECK(e.publishEvent("move", true, id));
  CHECK(!e.acknowledge("unknown"));
  e.advanceTime(0);
  CHECK(task.state() == S::Running);
  CHECK(e.acknowledge(id, true));
  e.advanceTime(0);
  CHECK(task.state() == S::Succeeded);
  auto early = e.sendCommand("move");
  CHECK(early && e.acknowledge(*early));
  auto t = e.submitFromText(tree("<WaitForAck command_id=\"" + *early + "\"/>"));
  e.advanceTime(0);
  CHECK(t.state() == S::Succeeded);
  Engine other;
  CHECK(!other.acknowledge(*early));
  auto pending = e.sendCommand("move");
  CHECK(pending);
  auto lost = e.submitFromText(tree("<WaitForAck command_id=\"" + *pending + "\"/>"));
  e.advanceTime(0);
  CHECK(lost.state() == S::Running);
  e.discardEventsThrough(e.subscribe().after);
  e.advanceTime(0);
  CHECK(lost.state() == S::Failed);
}
void state() {
  Engine e(std::make_shared<VirtualClock>());
  EngineLimits limits;
  limits.max_state_keys = 1;
  e.setLimits(limits);
  CHECK(e.setState("ready", true, 10));
  CHECK(!e.setState("busy", false));
  auto xml = tree(R"(<CheckState key="ready" equals="true" max_age_ms="5"/>)");
  e.advanceTime(5);
  auto a = e.submitFromText(xml);
  e.advanceTime(0);
  CHECK(a.state() == S::Succeeded);
  e.advanceTime(1);
  auto b = e.submitFromText(xml);
  e.advanceTime(0);
  CHECK(b.state() == S::Failed && e.getState("ready"));
  e.advanceTime(4);
  CHECK(e.setState("busy", true) && !e.getState("ready"));
}
void history() {
  Engine e(std::make_shared<VirtualClock>());
  EngineLimits l;
  l.max_events = 2;
  e.setLimits(l);
  auto c = e.subscribe("x");
  auto copy = c;
  CHECK(e.publishEvent("x", 1));
  auto wait = e.submitFromText(tree(R"(<WaitForEvent topic="x" correlation_id="ok"/>)"));
  e.advanceTime(0);
  CHECK(e.readEvent(c).event->payload == 1 && e.readEvent(copy).event->payload == 1);
  CHECK(e.publishEvent("x", 1));
  e.advanceTime(0);
  CHECK(wait.state() == S::Running);
  CHECK(e.publishEvent("x", 1, "ok"));
  e.advanceTime(0);
  CHECK(wait.state() == S::Succeeded);
  EventCursor stale;
  CHECK(e.readEvent(stale).status == ReadStatus::Gap);
  CHECK(e.eventStats()["dropped"] == 1);
  auto replay = e.submitFromText(tree(
      R"(<Sequence><WaitForEvent topic="x" after="1" sequence="{s}"/><WaitForEvent topic="x" after="{s}"/></Sequence>)"));
  auto gap = e.submitFromText(tree(R"(<WaitForEvent topic="x" after="0"/>)"));
  e.advanceTime(0);
  CHECK(replay.state() == S::Succeeded && gap.state() == S::Failed);
  l.event_overflow = EventOverflow::RejectNewest;
  e.setLimits(l);
  CHECK(!e.publishEvent("x") && e.eventStats()["rejected"] == 1);
  e.discardEventsThrough(3);
  CHECK(e.publishEvent("x"));
  auto cancel = e.submitFromText(tree(R"(<WaitForEvent topic="x"/>)"));
  e.advanceTime(0);
  CHECK(cancel.state() == S::Running && cancel.cancel());
  e.advanceTime(0);
  CHECK(cancel.state() == S::Canceled);
}
void concurrent() {
  Engine e;
  auto cursor = e.subscribe();
  std::vector<std::thread> threads;
  for (int i = 0; i < 4; ++i)
    threads.emplace_back([&] {
      for (int j = 0; j < 100; ++j)
        CHECK(e.publishEvent("x", j));
    });
  for (auto& t : threads)
    t.join();
  for (uint64_t i = 1; i <= 400; ++i) {
    auto r = e.readEvent(cursor);
    CHECK(r.event && r.event->sequence == i);
  }
  CHECK(e.readEvent(cursor).status == ReadStatus::Empty);
  auto live = e.submitFromText(tree(R"(<WaitForEvent topic="live" after="400"/>)"));
  CHECK(e.publishEvent("live"));
  CHECK(live.waitFor(2s) == S::Succeeded);
}
} // namespace
int main() {
  commands();
  state();
  history();
  concurrent();
}
