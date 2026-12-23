#include <nebulabt/core/engine_pool.hpp>
#include <nebulabt/adapters/game.hpp>
#include <nebulabt/core/engine.hpp>
#include <nebulabt/version.hpp>
#include <nebulabt/core/studio.hpp>

#include <iostream>
#include <sstream>
#include <string_view>

// CMake package versions omit the optional SemVer prerelease suffix.
constexpr std::string_view runtime_version = nebulabt::kVersion;
static_assert(runtime_version.substr(0, runtime_version.find('-')) == EXPECTED_PACKAGE_VERSION,
              "Installed headers and CMake package versions must match");

int main() {
  nebulabt::game::GameLoop game;
  if (game.tick(std::chrono::milliseconds(16)).game_ms != 16) return 9;
  nebulabt::Engine engine;
  auto cursor = engine.subscribe("installed");
  if (!engine.publishEvent("installed") || !engine.readEvent(cursor).event) return 4;
  nebulabt::SchedulingOptions limits;
  limits.capacities["io"] = 2;
  if (!engine.configureScheduling(limits)) return 3;
  nebulabt::TaskSpec spec;
  spec.requests = {{"io", nebulabt::ResourceMode::Capacity, 1}};
  engine.onStateChanged([](const nebulabt::TaskTransition&) {});
  auto pool = std::make_shared<nebulabt::ThreadPoolExecutor>(1, 4);
  engine.registerBlockingAction("Background", pool, [](const nebulabt::WorkContext&) {
    return nebulabt::WorkResult{};
  });
  engine.installAdapter({"Example", "1", [pool](nebulabt::AdapterBuilder& b) {
    b.blocking("Ping", pool, [](const nebulabt::WorkContext&) { return nebulabt::WorkResult{}; });
  }});
  auto task = engine.submitFromText(R"(
    <root BTCPP_format="4"><BehaviorTree ID="smoke">
      <Sequence><Sleep msec="10"/><Background/><Example_Ping/></Sequence>
    </BehaviorTree></root>)", spec);
  if (!task || task.waitFor(std::chrono::seconds(2)) != nebulabt::TaskState::Succeeded) {
    return 1;
  }
  if (!engine.activeTasks().empty() || task.snapshot().at("outcome_code") != "SUCCESS") return 2;
  if (engine.resourceSnapshot()["resources"]["io"]["used_units"] != 0) return 4;
  const auto xml = R"(<root BTCPP_format="4"><BehaviorTree ID="child"><AlwaysSuccess/></BehaviorTree></root>)";
  nebulabt::EnginePool engines(2, [xml](nebulabt::Engine& e, size_t) { e.prepareTemplate("test", xml); });
  auto routed = engines.submitTemplate("test", {}, 1);
  if (!routed.task || routed.worker != 1 || routed.task.wait() != nebulabt::TaskState::Succeeded) return 11;
  engines.close();
  if (!engines.waitIdle(std::chrono::seconds(2)) || !engines.stats().closed) return 12;
  auto group = engine.submitGroup({{{"first", xml}, {"second", xml, {"first"}}}});
  if (!group || group.waitFor(std::chrono::seconds(2)) != nebulabt::TaskState::Succeeded) return 5;
  nebulabt::GroupRecovery recovery{nebulabt::fileGroupStore(""), "installed"};
  if (engine.submitGroup({{{"bad-path", xml}}}, recovery)) return 6;
#ifndef NEBULABT_NO_STUDIO_RECORDER
  nebulabt::StudioRecorder studio;
  studio.capture(engine, {{"example", group}});
  if (studio.report().at("frames").size() != 1) return 7;
  std::ostringstream capture;
  studio.stream(capture);
  if (nlohmann::json::parse(capture.str()).at("frames").size() != 1) return 8;
#else
  try {
    engine.enableStudio(0);
    return 10;
  } catch (const std::runtime_error&) {
    // Core retains the Engine entry point but has no server.
  }
#endif
  std::cout << "NebulaBT " << nebulabt::kVersion << " installed runtime OK\n";
}
