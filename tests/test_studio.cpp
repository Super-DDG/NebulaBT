#include <nebulabt/core/engine.hpp>
#include <nebulabt/core/studio.hpp>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <thread>
#include <sstream>
#include <future>

using namespace nebulabt;
using namespace std::chrono_literals;
using S = TaskState;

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
struct ModelAction : NebulaAction {
  BT::PortsList providedPorts() const override {
    return {BT::InputPort<int>("speed", 123456, "PRIVATE_DEFAULT"),
            BT::OutputPort<int>("distance")};
  }
  BT::NodeStatus start(NebulaCtx&, const Done&) override { return BT::NodeStatus::SUCCESS; }
};
void models() {
  Engine e;
  e.registerAction("Drive", std::make_shared<ModelAction>());
  StudioRecorder off;
  off.capture(e);
  CHECK(!off.report()["frames"][0].contains("action_models"));
  StudioOptions options;
  options.publish_action_models = true;
  StudioRecorder on(1, options);
  on.capture(e);
  auto data = on.report()["frames"][0]["action_models"];
  CHECK(data.size() == 1 && data[0][0] == "Drive" && data[0][1].size() == 2);
  CHECK(data.dump().find("PRIVATE_DEFAULT") == std::string::npos);
  CHECK(data.dump().find("123456") == std::string::npos);
}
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
void board() {
  Engine e(std::make_shared<VirtualClock>());
  TaskSpec spec;
  spec.task_id = "arm";
  spec.params = {{"position", "12"}, {"secret", "DO_NOT_SEND"}, {"large", "VALUE_TOO_BIG"}};
  auto t = e.submitFromText(tree(R"(<WaitForSignal key="go"/>)"), spec);
  spec.task_id = "other";
  spec.params["position"] = "PRIVATE";
  auto other = e.submitFromText(tree(R"(<AlwaysSuccess/>)"), spec);
  e.advanceTime(0);
  StudioOptions options;
  options.blackboard_keys["arm"] = {"position", "missing", "large"};
  options.max_value_bytes = 10;
  StudioRecorder studio(2, options);
  studio.capture(e, {}, {other});
  std::ostringstream stream;
  studio.stream(stream);
  auto frame = nlohmann::json::parse(stream.str())["frames"][0];
  CHECK(stream.str().back() == '\n' && stream.str().find("DO_NOT_SEND") == std::string::npos);
  CHECK(stream.str().find("PRIVATE") == std::string::npos &&
        stream.str().find("VALUE_TOO_BIG") == std::string::npos);
  CHECK(frame["tasks"][0]["blackboard"].size() == 1);
  CHECK(frame["tasks"][0]["blackboard"]["position"] == "12");
  CHECK(frame["tasks"][0]["board_omitted"][0] == "large");
  CHECK(!frame["tasks"][1].contains("blackboard"));
  CHECK(!frame["tasks"][0].contains("tree"));
  CHECK(e.publishSignal("go", true));
  e.advanceTime(1);
  studio.capture(e, {}, {t}, true);
  std::ostringstream latest;
  studio.stream(latest);
  auto msg = nlohmann::json::parse(latest.str());
  CHECK(msg["frames"].size() == 1 && msg["frames"][0]["tasks"][0]["state"] == "SUCCEEDED");
  CHECK(msg["frames"][0]["tasks"][0]["blackboard"]["position"] == "12");
  options.blackboard_keys["arm"] = {"@task_id"};
  bool invalid = false;
  try {
    StudioRecorder bad(2, options);
  } catch (const std::invalid_argument&) {
    invalid = true;
  }
  CHECK(invalid);
}

void busy() {
  Engine engine;
  std::promise<void> entered, resume;
  auto gate = resume.get_future().share();
  engine.onStateChanged([&](const TaskTransition& t) {
    if (t.to == S::Running) {
      entered.set_value();
      gate.wait();
    }
  });
  auto task = engine.submitFromText(ok);
  CHECK(entered.get_future().wait_for(5s) == std::future_status::ready);
  StudioOptions options;
  options.inspection_timeout = 10ms;
  StudioRecorder r(2, options);
  r.capture(engine, {}, {}, true);
  r.capture(engine, {}, {}, true);
  auto frames = r.report()["frames"];
  CHECK(frames[0]["tasks"][0]["inspection_error"] == "inspection timeout");
  CHECK(frames[1]["tasks"][0]["inspection_error"] == "previous inspection pending");
  resume.set_value();
  CHECK(task.waitFor(5s) == S::Succeeded);
}
void manual() {
  Engine engine;
  engine.setExternalLoop(true);
  auto t = engine.submitFromText(tree(R"(<WaitForSignal key="ready"/>)"));
  engine.poll();
  StudioRecorder recorder;
  recorder.capture(engine, {}, {}, true);
  CHECK(recorder.report()["frames"][0]["tasks"][0].contains("inspection_error"));
  CHECK(recorder.report()["frames"][0]["tasks"][0]["waiting_signals"][0] == "ready");
  CHECK(t.cancel());
  engine.poll();
}
} // namespace
int main() {
  models();
  record();
  manual();
  board();
  busy();
}
