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
  auto task = engine.submitFromText(R"(
    <root BTCPP_format="4"><BehaviorTree ID="smoke">
      <Sequence><Sleep msec="10"/><AlwaysSuccess/></Sequence>
    </BehaviorTree></root>)");
  if (!task || task.waitFor(std::chrono::seconds(2)) != nebulabt::TaskState::Succeeded) {
    return 1;
  }
  std::cout << "NebulaBT " << nebulabt::kVersion << " installed runtime OK\n";
}
