#include <nebulabt/core/engine.hpp>
#include <nebulabt/sdk/action.hpp>
#include <iostream>
#include <memory>
#include <string>

using namespace nebulabt;

class Label final : public NebulaAction {
public:
  BT::PortsList providedPorts() const override {
    return {BT::InputPort<std::string>("part"), BT::OutputPort<std::string>("ticket")};
  }
  BT::NodeStatus start(NebulaCtx& ctx, const Done&) override {
    const auto id = ctx.in<std::string>("part");
    if (id.empty()) return BT::NodeStatus::FAILURE;
    ctx.out("ticket", std::string("QA-") + id);
    return BT::NodeStatus::SUCCESS;
  }
};

class Print final : public NebulaAction {
public:
  BT::PortsList providedPorts() const override {
    return {BT::InputPort<std::string>("ticket")};
  }
  BT::NodeStatus start(NebulaCtx& ctx, const Done&) override {
    std::cout << ctx.in<std::string>("ticket") << '\n';
    return BT::NodeStatus::SUCCESS;
  }
};

int main() {
  Engine engine;
  engine.registerAction("Label", std::make_shared<Label>());
  engine.registerAction("Print", std::make_shared<Print>());
  TaskSpec spec;
  spec.params["id"] = "P42";
  auto task = engine.submitFromFile("./label.xml", spec);
  if (!task) {
    std::cerr << task.error() << '\n';
    return 1;
  }
  return task.wait() == TaskState::Succeeded ? 0 : 2;
}
