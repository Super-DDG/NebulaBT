#include "nebulabt/core/engine.hpp"
#include <iostream>
#include <stdexcept>

int main() try {
  nebulabt::Engine engine;
  for (auto name : {"Conveyor", "Inspection"}) {
    nebulabt::TaskSpec spec;
    spec.task_id = name;
    auto task = engine.submitFromText(
        R"(<root BTCPP_format="4"><BehaviorTree ID="Main"><WaitForEvent topic="start"/></BehaviorTree></root>)",
        spec);
    if (!task)
      throw std::runtime_error(task.error());
  }
  std::cout << engine.enableStudio() << std::endl;
  // The application owns its main loop. Enter restarts monitoring, EOF exits.
  std::string line;
  while (std::getline(std::cin, line)) {
    engine.disableStudio();
    std::cout << engine.enableStudio() << std::endl;
  }
  return 0;
} catch (const std::exception& e) {
  std::cerr << e.what() << std::endl;
  return 1;
}
