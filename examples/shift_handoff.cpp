// Transfer an inspection result across workers without sharing mutable node state.
#include <nebulabt/core/engine_pool.hpp>
#include <iostream>
using namespace nebulabt;
using namespace std::chrono_literals;

int main() {
  EnginePoolOptions options;
  options.max_active_tasks = 8;
  options.resource_workers["camera"] = 1;
  EnginePool pool(
      2,
      [](Engine& e, size_t) {
        e.prepareTemplate(
            "stage",
            R"(<root BTCPP_format="4"><BehaviorTree ID="Stage"><AlwaysSuccess/></BehaviorTree></root>)");
      },
      options);

  TaskSpec inspect;
  inspect.task_id = "inspect-42";
  inspect.resources = {"camera"};
  inspect.params["part"] = "P42";
  auto a = pool.submitTemplate("stage", inspect);
  if (!a.task || a.task.waitFor(2s) != TaskState::Succeeded)
    return 1;

  TaskSpec pack;
  pack.task_id = "pack-42";
  pack.resources = {"packer"};
  pack.inherit_blackboard_from = a.task.taskId();
  auto b = pool.submitTemplate("stage", pack, 0, a.worker);
  if (!b.task) {
    std::cerr << b.task.error() << '\n';
    return 2;
  }
  pool.close();
  if (!pool.waitIdle(2s) || b.task.state() != TaskState::Succeeded)
    return 3;
  auto part = b.task.explain(true).at("blackboard").at("part").get<std::string>();
  std::cout << part << ": camera[" << a.worker << "] -> packer[" << b.worker << "]\n";
  return a.worker == 1 && b.worker == 0 && part == "P42" ? 0 : 4;
}
