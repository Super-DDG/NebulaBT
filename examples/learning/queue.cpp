#include <nebulabt/core/engine.hpp>
#include <iostream>
#include <memory>
#include <string>

using namespace nebulabt;

int main() {
  Engine engine(std::make_shared<VirtualClock>());
  engine.setExternalLoop();
  auto submit = [&](const std::string& id, int priority) {
    TaskSpec spec;
    spec.task_id = id;
    spec.resources = {"camera"};
    spec.resource_policy = ResourcePolicy::Queue;
    spec.priority = priority;
    // Each job has a distinct release signal. A retained value must not release its successor.
    return engine.submitFromText(
        R"(<root BTCPP_format="4"><BehaviorTree ID="Inspect"><WaitForSignal key="release.)" +
        id + R"(" equals="true"/></BehaviorTree></root>)", spec);
  };
  auto a = submit("A", 0);
  engine.poll();
  auto b = submit("B", 1);
  auto c = submit("C", 10);
  engine.poll();
  if (!a || !b || !c || a.state() != TaskState::Running ||
      b.state() != TaskState::Queued || c.state() != TaskState::Queued) return 1;
  auto release = [&](const std::string& id) {
    engine.publishSignal("release." + id, true);
    engine.poll();
  };
  release("A");
  if (a.state() != TaskState::Succeeded || c.state() != TaskState::Running ||
      b.state() != TaskState::Queued) return 2;
  release("C");
  if (c.state() != TaskState::Succeeded || b.state() != TaskState::Running) return 3;
  release("B");
  if (b.state() != TaskState::Succeeded) return 4;
  std::cout << "camera: A -> C -> B\n";
}
