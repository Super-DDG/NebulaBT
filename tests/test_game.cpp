#include <nebulabt/adapters/game.hpp>
#include <nebulabt/core/scheduler.hpp>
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
template <class E, class F> void rejects(F f) {
  try {
    f();
  } catch (const E&) {
    return;
  }
  CHECK(false);
}
void timeControl() {
  game::GameLoop loop;
  auto& e = loop.engine();
  auto task = e.submitFromText(tree(R"(<Game_Wait ms="3"/>)"));
  const FrameBudget countOnly{64, 0us};
  loop.setPaused(true);
  CHECK(loop.tick(1s).jobs == 0 && loop.nowMs() == 0);
  loop.setPaused(false);
  CHECK(loop.tick(0us, countOnly).jobs > 0 && task.state() == TaskState::Running);
  loop.setScale(500);
  for (int i = 0; i < 4; ++i)
    loop.tick(500us, countOnly);
  CHECK(loop.nowMs() == 1);
  loop.setScale(2000);
  loop.tick(999us, countOnly);
  CHECK(loop.nowMs() == 2 && task.state() == TaskState::Running);
  loop.tick(1us, countOnly);
  CHECK(loop.nowMs() == 3 && task.state() == TaskState::Succeeded);
  rejects<std::invalid_argument>([&] { loop.tick(-1us); });
  rejects<std::invalid_argument>([&] { loop.setScale(0); });
  rejects<std::invalid_argument>([&] { loop.tick(1ms, {0, 0us}); });
  rejects<std::invalid_argument>([&] { loop.tick(1ms, {1, -1us}); });
  std::thread other([&] {
    rejects<std::logic_error>([&] { loop.tick(1ms); });
    rejects<std::logic_error>([&] { e.advanceFrame(10); });
  });
  other.join();
  CHECK(loop.nowMs() == 3);
  auto invalid = e.submitFromText(tree(R"(<Game_Wait ms="0"/>)"));
  loop.tick(0us, countOnly);
  CHECK(invalid.state() == TaskState::Failed && invalid.failures().at(0).code == "GAME_INTERVAL");
  auto cancel = e.submitFromText(tree(R"(<Game_Wait ms="10"/>)"));
  loop.tick(0us, countOnly);
  CHECK(cancel.cancel());
  loop.tick(0us, countOnly);
  loop.tick(1s, countOnly);
  CHECK(cancel.state() == TaskState::Canceled);
}
void tiers() {
  game::GameLoop loop;
  auto& engine = loop.engine();
  const FrameBudget budget{64, 0us};
  auto nearTask = engine.submitFromText(tree(R"(<Game_Wait ms="16"/>)"));
  auto farTask = engine.submitFromText(tree(R"(<Game_Wait ms="64"/>)"));
  CHECK(loop.tick(0ms, {1, 0us}).ready_remaining);
  loop.tick(0ms, budget);
  loop.tick(16ms, budget);
  CHECK(nearTask.state() == TaskState::Succeeded && farTask.state() == TaskState::Running);
  loop.setPaused(true);
  CHECK(loop.tick(1s, budget).game_ms == 16);
  loop.setPaused(false);
  loop.tick(48ms, budget);
  CHECK(farTask.state() == TaskState::Succeeded);
}
void budget() {
  Engine real;
  rejects<std::logic_error>([&] { real.advanceFrame(1); });
  Scheduler s;
  s.setVirtualClock(std::make_shared<VirtualClock>());
  s.start();
  s.setManualMode();
  std::string order;
  for (int i = 0; i < 3; ++i) {
    CHECK(s.callLater(1ms, [&] { order += 'T'; }));
    CHECK(s.post([&] { order += 'J'; }));
  }
  for (int i = 0; i < 6; ++i) {
    auto stats = s.advanceFrame(1, {1, 0us});
    CHECK(stats.jobs == 1 && stats.ready_remaining == (i < 5));
  }
  CHECK(order == "TJTJTJ");
  CHECK(s.post([&] {
    rejects<std::logic_error>([&] { s.advanceFrame(100); });
    CHECK(s.poll() == 0 && !s.advanceVirtualTime(100));
    std::this_thread::sleep_for(6ms);
  }));
  CHECK(s.post([&] { order += 'X'; }));
  auto limited = s.advanceFrame(0, {10, 2ms});
  CHECK(limited.jobs == 1 && limited.elapsed >= 2ms && limited.ready_remaining);
  CHECK(s.nowMs() == 6 && s.poll() == 1 && order.back() == 'X');
  s.drainAndStop();
}
} // namespace
int main() {
  timeControl();
  tiers();
  budget();
}
