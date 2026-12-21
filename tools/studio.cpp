#include "nebulabt/core/engine.hpp"
#include "nebulabt/core/studio.hpp"
#include "studio_template.hpp"
#include <fstream>
#include <iostream>

namespace {
using namespace nebulabt;
using Json = nlohmann::json;
std::string tree(const std::string& body) {
  return R"(<root BTCPP_format="4"><BehaviorTree ID="Main">)" + body + "</BehaviorTree></root>";
}
Json demo() {
  Engine engine(std::make_shared<VirtualClock>());
  TaskSpec service;
  service.task_id = "Calibrate";
  service.resources = {"arm"};
  service.trace_nodes = true;
  auto owner = engine.submitFromText(
      tree(R"(<Sequence><AlwaysSuccess/><WaitForSignal key="arm.ready"/></Sequence>)"), service);
  engine.advanceTime(0);
  TaskGroup group;
  auto step = [&](std::string id, std::string xml, std::vector<std::string> parents,
                  std::vector<std::string> resources = {}, uint64_t timeout = 0) {
    TaskSpec spec;
    spec.task_id = id;
    spec.trace_nodes = true;
    spec.timeout_ms = timeout;
    spec.resources = std::move(resources);
    spec.resource_policy = ResourcePolicy::Queue;
    group.tasks.push_back({id, tree(xml), std::move(parents), spec});
  };
  step("Receive", "<AlwaysSuccess/>", {});
  step("Pick", R"(<Sequence><AlwaysSuccess/><WaitForSignal key="pick.done"/></Sequence>)",
       {"Receive"}, {"arm", "camera"});
  step("Inspect", R"(<WaitForEvent topic="vision.ok"/>)", {"Receive"}, {"camera"});
  step("Stock", "<AlwaysSuccess/>", {"Receive"});
  auto command = [](std::string topic) {
    return R"(<Sequence><SendCommand topic=")" + topic +
           R"(" command_id="{cid}"/><WaitForAck command_id="{cid}"/></Sequence>)";
  };
  step("Pack", command("pack"), {"Pick", "Inspect", "Stock"});
  step("Dispatch", command("dispatch"), {"Pack"}, {}, 800);
  auto groupRun = engine.submitGroup(group);
  if (!owner || !groupRun)
    throw std::runtime_error("Studio demo submission failed");
  StudioRecorder recorder;
  auto frame = [&](uint64_t delay) {
    engine.advanceTime(delay);
    recorder.capture(engine, {{"Fulfillment", groupRun}}, {owner}, true);
  };
  frame(0);
  frame(180);
  frame(240);
  engine.publishSignal("arm.ready", true);
  frame(220);
  engine.publishSignal("pick.done", true);
  frame(320);
  auto commands = engine.subscribe("pack", EventKind::Command);
  engine.publishEvent("vision.ok");
  frame(260);
  auto cmd = engine.readEvent(commands);
  if (!cmd.event || !engine.acknowledge(cmd.event->correlation_id))
    throw std::runtime_error("demo command missing");
  frame(190);
  frame(400);
  frame(400);
  if (groupRun.state() != TaskState::Failed)
    throw std::runtime_error("demo timeout missing");
  auto report = recorder.report();
  report["demo"] = true;
  return report;
}
} // namespace
int studioCommand(int argc, char** argv) {
  if (argc != 3 && argc != 4) {
    std::cerr << "usage: nebula studio <output.html> [recording.json]\n";
    return 2;
  }
  try {
    Json report;
    if (argc == 4) {
      std::ifstream input(argv[3]);
      input >> report;
      if (report.at("format") != "nebulabt.studio/1" || !report.at("frames").is_array() ||
          report.at("frames").empty())
        throw std::runtime_error("invalid Studio recording");
    } else
      report = demo();
    std::string payload;
    for (char c : report.dump()) {
      if (c == '<')
        payload += "\\u003c";
      else
        payload += c;
    }
    std::string html = studioHtml;
    const std::string token = "__NEBULA_REPORT__";
    html.replace(html.find(token), token.size(), payload);
    std::ofstream out;
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.open(argv[2], std::ios::binary);
    out << html;
    out.close();
    std::cout << "Studio: " << argv[2] << " (" << report.at("frames").size() << " frames)\n";
    return 0;
  } catch (const std::exception& e) {
    std::cerr << "studio: " << e.what() << "\n";
    return 2;
  }
}
