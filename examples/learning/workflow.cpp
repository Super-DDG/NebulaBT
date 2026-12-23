#include <iostream>
#include <utility>
#include <nebulabt/core/engine.hpp>

int main() {
  nebulabt::Engine engine;
  const auto xml = R"(<root BTCPP_format="4"><BehaviorTree ID="step"><AlwaysSuccess/></BehaviorTree></root>)";
  nebulabt::TaskGroup group;
  group.max_parallel = 2;
  group.tasks = {{"inventory", xml}, {"payment", xml},
                 {"dispatch", xml, {"inventory", "payment"}}};
  auto run = engine.submitGroup(std::move(group));
  if (!run) return 1;
  if (run.join() != nebulabt::TaskState::Succeeded) return 2;
  std::cout << "completed: " << run.results().size() << '\n';
  return run.results().size() == 3 ? 0 : 3;
}
