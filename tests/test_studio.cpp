#include <nebulabt/core/engine.hpp>
#include <nebulabt/core/studio.hpp>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <thread>

using namespace nebulabt;
using namespace std::chrono_literals;
using S = TaskState;
using C = ChildStatus;

#define CHECK(expr)                                                                                \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      std::cerr << __LINE__ << ": " #expr "\n";                                                    \
      std::exit(1);                                                                                \
    }                                                                                              \
  } while (false)

namespace {
std::string tree(const std::string& body) {
  return R"(<root BTCPP_format="4"><BehaviorTree ID="t">)" + body + "</BehaviorTree></root>";
}
const auto ok = tree("<AlwaysSuccess/>");
void record() {
  Engine e(std::make_shared<VirtualClock>());
  StudioRecorder capture(2);
  TaskSpec owner;
  owner.task_id = "owner";
  owner.resources = {"arm"};
  owner.params["secret"] = "PRIVATE_PAYLOAD";
  auto a = e.submitFromText(tree(R"(<WaitForSignal key="ready"/>)"), owner);
  TaskSpec queued = owner;
  queued.resource_policy = ResourcePolicy::Queue;
  queued.task_id = "next";
  TaskGroup g{{{"pick", ok, {}, queued}, {"ship", ok, {"pick"}}}};
  auto run = e.submitGroup(g);
  auto id = e.sendCommand("pick", "PRIVATE_PAYLOAD");
  CHECK(id && e.acknowledge(*id, "PRIVATE_PAYLOAD"));
  e.advanceTime(0);
  capture.capture(e, {{"order", run}}, {a}, true);
  auto report = capture.report();
  CHECK(report.dump().find("PRIVATE_PAYLOAD") == std::string::npos);
  auto f = report["frames"][0];
  CHECK(f["tasks"][0]["waiting_for"][0]["blocked_by"] == "owner");
  CHECK(f["leases"]["resources"]["arm"]["owners"][0]["task_id"] == "owner");
  CHECK(f["tasks"][1]["tree"]["type"] == "WaitForSignal");
  CHECK(f["events"][0]["id"] == f["events"][1]["id"] && f["events"][1]["kind"] == "ACK");
  CHECK(f["groups"][0]["children"][1]["depends_on"][0] == "pick");
  CHECK(e.publishSignal("ready", true));
  e.advanceTime(10);
  CHECK(run.state() == S::Succeeded);
  capture.capture(e, {{"order", run}}, {a});
  e.advanceTime(5);
  capture.capture(e, {{"order", run}}, {a});
  report = capture.report();
  CHECK(report["dropped"] == 1 && report["frames"].size() == 2);
  CHECK(report["frames"][1]["ms"] == 15);
  CHECK(report["frames"][1]["groups"][0]["children"][1]["depends_on"][0] == "pick");
  auto path = std::filesystem::temp_directory_path() /
              ("studio-" + run.results()[1].task.taskId() + ".json");
  capture.write(path.string());
  std::ifstream in(path);
  CHECK(nlohmann::json::parse(in) == report);
  std::filesystem::remove(path);
}
void manual() {
  Engine engine;
  engine.setExternalLoop(true);
  auto t = engine.submitFromText(tree(R"(<WaitForSignal key="ready"/>)"));
  engine.poll();
  StudioRecorder recorder;
  recorder.capture(engine);
  CHECK(recorder.report()["frames"][0]["tasks"][0]["waiting_signals"][0] == "ready");
  CHECK(t.cancel());
  engine.poll();
}
} // namespace
int main() {
  record();
  manual();
}
