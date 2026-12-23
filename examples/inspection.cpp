// A sensor may reply late or never reply. Reproduce both outcomes without sleeping.
#include <nebulabt/core/engine.hpp>
#include <iostream>
using namespace nebulabt;

int main() {
  Engine engine(std::make_shared<VirtualClock>());
  engine.setExternalLoop();
  engine.prepareTemplate("inspect", R"(
    <root BTCPP_format="4"><BehaviorTree ID="Inspect">
      <Sequence>
        <WaitForSignal key="part.ready"/>
        <AlwaysSuccess name="RecordPass"/>
      </Sequence>
    </BehaviorTree></root>)");

  TaskSpec spec;
  spec.task_id = "first";
  spec.timeout_ms = 50;
  auto first = engine.submitTemplate("inspect", spec);
  if (!first) {
    std::cerr << first.error() << '\n';
    return 1;
  }
  engine.advanceTime(50);
  const auto outcome = first.snapshot().at("outcome_code").get<std::string>();
  std::cout << "first: " << outcome << '\n';
  if (first.state() != TaskState::Failed || outcome != "TASK_TIMEOUT")
    return 2;

  // A new instance has a fresh blackboard. The signal belongs to the engine.
  spec.task_id = "second";
  auto second = engine.submitTemplate("inspect", spec);
  if (!second) {
    std::cerr << second.error() << '\n';
    return 3;
  }
  engine.poll();
  if (second.state() != TaskState::Running || !engine.publishSignal("part.ready", true))
    return 4;
  engine.poll();
  std::cout << "second: " << second.snapshot().at("outcome_code").get<std::string>() << '\n';
  return second.state() == TaskState::Succeeded ? 0 : 5;
}
