#include "nebulabt/core/engine.hpp"
#include "nebulabt/core/studio.hpp"
#include <iostream>
#include <stdexcept>

class InspectPart final : public nebulabt::NebulaAction {
public:
  BT::PortsList providedPorts() const override { return {BT::InputPort<int>("station")}; }
  BT::NodeStatus start(nebulabt::NebulaCtx&, const nebulabt::Done&) override {
    return BT::NodeStatus::SUCCESS;
  }
};

int main() try {
  nebulabt::Engine engine;
  engine.registerAction("InspectPart", std::make_shared<InspectPart>());
  nebulabt::StudioOptions options;
  options.publish_action_models = true;
  for (auto name : {"Conveyor", "Inspection"}) {
    nebulabt::TaskSpec spec;
    spec.task_id = name;
    auto task = engine.submitFromText(
        R"(<root BTCPP_format="4"><BehaviorTree ID="Main"><WaitForEvent topic="start"/></BehaviorTree></root>)",
        spec);
    if (!task)
      throw std::runtime_error(task.error());
  }
  std::cout << engine.enableStudio(8765, options) << std::endl;
  // The application owns its main loop. Enter restarts monitoring, EOF exits.
  std::string line;
  while (std::getline(std::cin, line)) {
    engine.disableStudio();
    std::cout << engine.enableStudio(8765, options) << std::endl;
  }
  return 0;
} catch (const std::exception& e) {
  std::cerr << e.what() << std::endl;
  return 1;
}
