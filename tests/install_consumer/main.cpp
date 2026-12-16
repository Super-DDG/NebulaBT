#include <nebulabt/core/engine.hpp>
#include <nebulabt/version.hpp>

#include <iostream>

int main() {
  nebulabt::Engine engine;
  auto task = engine.submitFromText(R"(
    <root BTCPP_format="4"><BehaviorTree ID="smoke">
      <Sequence><Sleep msec="10"/><AlwaysSuccess/></Sequence>
    </BehaviorTree></root>)");
  if (!task || task.waitFor(std::chrono::seconds(2)) != nebulabt::TaskState::Succeeded) {
    return 1;
  }
  std::cout << "NebulaBT " << nebulabt::kVersion << " installed runtime OK\n";
}
