#include <nebulabt/core/engine.hpp>
#include <nebulabt/sdk/action.hpp>
#include <chrono>
#include <iostream>
#include <memory>

using namespace nebulabt;
using namespace std::chrono_literals;

class Sensor final : public NebulaAction {
public:
  BT::PortsList providedPorts() const override { return {}; }
  BT::NodeStatus start(NebulaCtx& ctx, const Done& done) override {
    // Simulate a device without sleeping. The engine cancels this timer on halt.
    if (!ctx.scheduleTimer(10ms, [done] { done(BT::NodeStatus::SUCCESS, {}); }))
      return BT::NodeStatus::FAILURE;
    return BT::NodeStatus::RUNNING;
  }
};

int main() {
  Engine engine(std::make_shared<VirtualClock>());
  engine.setExternalLoop();
  engine.registerAction("Sensor", std::make_shared<Sensor>());
  const auto xml = R"(<root BTCPP_format="4"><BehaviorTree ID="Read">
    <Sensor/>
  </BehaviorTree></root>)";
  auto read = engine.submitFromText(xml);
  if (!read) return 1;
  engine.poll();
  if (read.state() != TaskState::Running) return 2;
  engine.advanceTime(10);
  if (read.state() != TaskState::Succeeded) return 3;
  auto canceled = engine.submitFromText(xml);
  if (!canceled) return 4;
  engine.poll();
  if (!canceled.cancel()) return 5;
  engine.poll();
  engine.advanceTime(10);
  if (canceled.state() != TaskState::Canceled) return 6;
  std::cout << "read=Succeeded canceled=Canceled\n";
}
