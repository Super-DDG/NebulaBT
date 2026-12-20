#include <nebulabt/core/engine.hpp>
#include <nebulabt/version.hpp>

#include <iostream>
#include <string_view>

// CMake package versions omit the optional SemVer prerelease suffix.
constexpr std::string_view runtime_version = nebulabt::kVersion;
static_assert(runtime_version.substr(0, runtime_version.find('-')) == EXPECTED_PACKAGE_VERSION,
              "Installed headers and CMake package versions must match");

int main() {
  nebulabt::Engine engine;
  engine.onStateChanged([](const nebulabt::TaskTransition&) {});
  auto pool = std::make_shared<nebulabt::ThreadPoolExecutor>(1, 4);
  engine.registerBlockingAction("Background", pool, [](const nebulabt::WorkContext&) {
    return nebulabt::WorkResult{};
  });
  auto task = engine.submitFromText(R"(
    <root BTCPP_format="4"><BehaviorTree ID="smoke">
      <Sequence><Sleep msec="10"/><Background/></Sequence>
    </BehaviorTree></root>)");
  if (!task || task.waitFor(std::chrono::seconds(2)) != nebulabt::TaskState::Succeeded) {
    return 1;
  }
  if (!engine.activeTasks().empty() || task.snapshot().at("outcome_code") != "SUCCESS") return 2;
  std::cout << "NebulaBT " << nebulabt::kVersion << " installed runtime OK\n";
}
