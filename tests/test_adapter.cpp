#include <nebulabt/core/studio.hpp>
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
struct Move : NebulaAction {
  int expected;
  explicit Move(int speed = 1) : expected(speed) {}
  BT::PortsList providedPorts() const override { return {BT::InputPort<int>("speed")}; }
  BT::NodeStatus start(NebulaCtx& ctx, const Done&) override {
    return ctx.in<int>("speed") == expected ? BT::NodeStatus::SUCCESS : BT::NodeStatus::FAILURE;
  }
};
template <class F> void rejected(F f) {
  try {
    f();
  } catch (const std::invalid_argument&) {
    return;
  }
  CHECK(false);
}
void instances() {
  Engine e;
  AdapterPlugin motion{"Motion", "1", [&](AdapterBuilder& b) {
                         CHECK(e.adapters().size() <= 2);
                         b.action("Move", std::make_shared<Move>(b.instance() == "Left" ? 2 : 3));
                       }};
  auto info = e.installAdapter(motion, "Right");
  CHECK(info.nodes.size() == 1 && info.nodes[0] == "Right_Move");
  e.installAdapter(motion, "Left");
  rejected([&] { e.installAdapter(motion, "Left"); });
  auto list = e.adapters();
  CHECK(list.size() == 2 && list[0].instance == "Left" && list[1].id == "Motion" &&
        list[1].version == "1");
  auto t = e.submitFromText(
      tree(R"(<Sequence><Left_Move speed="2"/><Right_Move speed="3"/></Sequence>)"));
  CHECK(t && t.waitFor(5s) == TaskState::Succeeded);
#ifndef NEBULABT_NO_STUDIO_RECORDER
  StudioOptions opt;
  opt.publish_action_models = true;
  StudioRecorder rec(1, opt);
  rec.capture(e);
  auto models = rec.report()["frames"][0]["action_models"];
  CHECK(models.size() == 2 && models[0][0] == "Left_Move" && models[1][0] == "Right_Move" &&
        models[0][1].size() == 1);
#endif
}
void conflicts() {
  Engine e;
  auto add = [](AdapterBuilder& b) { b.action("Move", std::make_shared<Move>()); };
  rejected([&] { e.installAdapter({"1Bad", "1", add}); });
  rejected([&] { e.installAdapter({"Bot", "1", add}, std::string(76, 'a')); });
  rejected([&] { e.installAdapter({"Bot", "1", {}}); });
  rejected([&] { e.installAdapter({"Bot", "1", [](AdapterBuilder&) {}}); });
  rejected([&] {
    e.installAdapter({"Bot", "1", [&](AdapterBuilder& b) {
                        add(b);
                        add(b);
                      }});
  });
  rejected([&] {
    e.installAdapter({"Bot", "1", [](AdapterBuilder& b) { b.action("Move", nullptr); }});
  });
  rejected([&] {
    e.installAdapter({"Bot", "1", [](AdapterBuilder& b) { b.blocking("Work", nullptr, {}); }});
  });
  try {
    e.installAdapter({"Bot", "1", [&](AdapterBuilder& b) {
                        add(b);
                        throw std::runtime_error("bind");
                      }});
    CHECK(false);
  } catch (const std::runtime_error&) {
  }
  e.registerAction("Bot_Stop", std::make_shared<Move>());
  rejected([&] {
    e.installAdapter({"Bot", "1", [&](AdapterBuilder& b) {
                        add(b);
                        b.action("Stop", std::make_shared<Move>());
                      }});
  });
  CHECK(e.adapters().empty());
  CHECK(e.installAdapter({"Bot", "1", add}).instance == "Bot");
  auto task =
      e.submitFromText(tree(R"(<Sequence><Bot_Move speed="1"/><Bot_Stop speed="1"/></Sequence>)"));
  CHECK(task && task.waitFor(5s) == TaskState::Succeeded);
}
void race() {
  Engine e;
  std::atomic<int> wins{0};
  auto install = [&] {
    try {
      e.installAdapter(
          {"Bot", "1", [](AdapterBuilder& b) { b.action("Move", std::make_shared<Move>()); }});
      ++wins;
    } catch (const std::invalid_argument&) {
    }
  };
  std::thread first(install), second(install);
  first.join();
  second.join();
  CHECK(wins == 1 && e.adapters().size() == 1);
}
void deadlines() {
  int calls = 0;
  auto pool = std::make_shared<testkit::ManualExecutor>();
  Engine e(std::make_shared<VirtualClock>());
  e.setExternalLoop();
  e.installAdapter({"Net", "1", [&](AdapterBuilder& b) {
                      b.blocking(
                          "Fetch", pool,
                          [&](const WorkContext&) {
                            ++calls;
                            return WorkResult{};
                          },
                          {}, 20ms);
                    }});
  auto xml = tree("<Net_Fetch/>");
  auto t = e.submitFromText(xml);
  e.poll();
  e.advanceTime(20);
  CHECK(t.state() == TaskState::Failed && !t.failures().empty() &&
        t.failures().front().code == "WORK_DEADLINE");
  CHECK(pool->runNext());
  e.poll();
  CHECK(calls == 0 && t.state() == TaskState::Failed);
  auto ok = e.submitFromText(xml);
  e.poll();
  CHECK(pool->runNext());
  e.poll();
  CHECK(ok.state() == TaskState::Succeeded && calls == 1);
}
} // namespace
int main() {
  instances();
  conflicts();
  race();
  deadlines();
}
