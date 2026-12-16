#include <nebulabt/core/engine.hpp>
#include <nebulabt/core/journal_file.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <thread>

using namespace nebulabt;
using BT::NodeStatus;
using nlohmann::json;
using namespace std::chrono_literals;

#define CHECK(condition)                                                       \
  do {                                                                         \
    if (!(condition)) {                                                        \
      std::cerr << __func__ << ':' << __LINE__ << ": " #condition "\n";         \
      std::exit(1);                                                            \
    }                                                                          \
  } while (false)

namespace {

std::string tree(const std::string& body) {
  return "<root BTCPP_format=\"4\"><BehaviorTree ID=\"work\">" + body +
         "</BehaviorTree></root>";
}

bool hasEvent(const TaskHandle& task, const std::string& event) {
  const auto journal = task.journal();
  return std::any_of(journal.begin(), journal.end(),
                     [&](const JournalEvent& entry) { return entry.event == event; });
}

class ReadCount final : public NebulaAction {
public:
  BT::PortsList providedPorts() const override { return {BT::InputPort<int>("count")}; }
  NodeStatus start(NebulaCtx& ctx, const Done&) override {
    return ctx.in<int>("count", -1) == 42 ? NodeStatus::SUCCESS : NodeStatus::FAILURE;
  }
};

class Device final : public NebulaAction {
public:
  BT::PortsList providedPorts() const override { return {BT::OutputPort<int>("count")}; }
  std::string operationId(const NebulaCtx&) const override { return "shipment-42"; }
  NodeStatus start(NebulaCtx& ctx, const Done&) override {
    ++starts;
    lastKey = ctx.operationKey();
    completed.emplace(lastKey, 42);
    return NodeStatus::RUNNING;
  }

  NodeStatus recover(NebulaCtx& ctx, const Done& done) override {
    ++queries;
    CHECK(ctx.operationKey() == lastKey);
    done(NodeStatus::SUCCESS, {{"count", completed.at(ctx.operationKey())}});
    return NodeStatus::RUNNING;
  }

  int starts = 0;
  int queries = 0;
  std::string lastKey;
  std::map<std::string, int> completed;
};

void registerDevice(Engine& engine, const std::shared_ptr<Device>& device) {
  engine.registerAction("Ship", device);
  engine.registerAction("ReadCount", std::make_shared<ReadCount>());
}

void testSignals() {
  Engine engine(std::make_shared<VirtualClock>());
  engine.registerAction("ReadCount", std::make_shared<ReadCount>());
  EngineLimits limits;
  limits.max_signal_keys = 2;
  engine.setLimits(limits);
  TaskSpec traced;
  traced.trace_nodes = true;
  const auto ready = tree("<Sequence><WaitForSignal key=\"device/ready\" equals=\"true\"/>"
                          "<WaitForSignal key=\"device/count\" value=\"{payload}\"/>"
                          "<AlwaysSuccess/></Sequence>");
  auto task = engine.submitFromText(ready, traced);
  auto wrong = engine.submitFromText(tree("<WaitForSignal key=\"device/ready\" equals=\"false\"/>"));
  CHECK(task && wrong);
  engine.advanceTime(0);
  CHECK(task.state() == TaskState::Running && wrong.state() == TaskState::Running);
  std::thread publisher([&] {
    CHECK(engine.publishSignal("device/count", json{{"count", 42}}));
    CHECK(engine.publishSignal("device/ready", true));
    CHECK(!engine.publishSignal("over-limit", true));
  });
  publisher.join();
  engine.advanceTime(0);
  CHECK(task.state() == TaskState::Succeeded && wrong.state() == TaskState::Running);
  CHECK(hasEvent(task, "node_status") && hasEvent(task, "signal_consumed"));
  auto retained = engine.submitFromText(ready);
  engine.advanceTime(0);
  CHECK(retained.state() == TaskState::Succeeded);
  const auto journal = task.journal();
  CHECK(journal.front().sequence == 1);
  CHECK(journal.back().sequence == journal.size());
  CHECK(journal.back().event == "finished");
  CHECK(wrong.cancel());
}

void testDurableOperation(const std::filesystem::path& temp) {
  const auto xml = tree("<Sequence><Ship count=\"{count}\"/><ReadCount count=\"{count}\"/></Sequence>");
  const auto device = std::make_shared<Device>();
  {
    Engine noStorage;
    registerDevice(noStorage, device);
    auto task = noStorage.submitFromText(xml);
    CHECK(task && task.waitFor(2s) == TaskState::Failed);
    CHECK(task.failures().front().code == "OPERATION_JOURNAL_WRITE_FAILED");
    CHECK(device->starts == 0);
  }

  const auto file = (temp / "operation.journal").string();
  {
    JournalFileWriter writer;
    CHECK(writer.open(file, false, JournalFsync::PerEvent));
    Engine initial(std::make_shared<VirtualClock>());
    initial.setDurableJournalSink([&](const JournalEvent& event) { return writer.append(event); });
    registerDevice(initial, device);
    auto task = initial.submitFromText(xml);
    initial.advanceTime(0);
    CHECK(task.state() == TaskState::Running);
    CHECK(device->starts == 1 && hasEvent(task, "operation_intent"));
    // The device has applied the effect, and the first engine has yet to see a result.
  }

  TaskSpec resumed;
  CHECK(readJournalFile(file, resumed.resume_journal));
  {
    Engine retry;
    retry.setDurableJournalSink([](const JournalEvent& event) {
      return event.event != "operation_committed";
    });
    registerDevice(retry, device);
    const auto task = retry.submitFromText(xml, resumed);
    CHECK(task && task.waitFor(2s) == TaskState::Failed);
    CHECK(!hasEvent(task, "operation_committed"));
    CHECK(task.failures().front().code == "OPERATION_JOURNAL_WRITE_FAILED");
    resumed.resume_journal = task.journal();
  }
  {
    Engine retry;
    retry.setDurableJournalSink([](const JournalEvent&) { return true; });
    registerDevice(retry, device);
    const auto task = retry.submitFromText(xml, resumed);
    CHECK(task && task.waitFor(2s) == TaskState::Succeeded);
    CHECK(hasEvent(task, "operation_committed"));
    resumed.resume_journal = task.journal();
  }
  {
    Engine restored;
    restored.setDurableJournalSink([](const JournalEvent&) { return true; });
    registerDevice(restored, device);
    const auto task = restored.submitFromText(xml, resumed);
    CHECK(task && task.waitFor(2s) == TaskState::Succeeded);
    CHECK(hasEvent(task, "operation_restored"));
    CHECK(device->starts == 1 && device->queries == 2);
  }
}

class Undo final : public NebulaAction {
public:
  BT::PortsList providedPorts() const override { return {BT::InputPort<std::string>("step")}; }
  NodeStatus start(NebulaCtx& ctx, const Done& done) override {
    const auto name = ctx.in<std::string>("step");
    starts.push_back(name);
    complete[name] = done;
    return NodeStatus::RUNNING;
  }
  std::vector<std::string> starts;
  std::map<std::string, Done> complete;
};

void testAsyncCompensation() {
  Engine engine(std::make_shared<VirtualClock>());
  auto undo = std::make_shared<Undo>();
  engine.registerAction("Undo", undo);
  TaskSpec doomed;
  doomed.resources = {"device"};
  doomed.trace_nodes = true;
  doomed.compensation_timeout_ms = 20;
  auto task = engine.submitFromText(tree(
      "<Sequence><Compensable id=\"A\"><AlwaysSuccess/><Undo step=\"A\"/></Compensable>"
      "<Compensable id=\"B\"><AlwaysSuccess/><Undo step=\"B\"/></Compensable>"
      "<AlwaysFailure/></Sequence>"), doomed);
  CHECK(task);
  engine.advanceTime(0);
  CHECK(task.state() == TaskState::Compensating);
  CHECK(undo->starts == std::vector<std::string>({"B"}));

  TaskSpec queued;
  queued.resources = {"device"};
  queued.resource_policy = ResourcePolicy::Queue;
  auto competitor = engine.submitFromText(tree("<AlwaysSuccess/>"), queued);
  CHECK(competitor);
  engine.advanceTime(0);
  CHECK(competitor.state() == TaskState::Queued);
  undo->complete.at("B")(NodeStatus::SUCCESS, {});
  engine.advanceTime(0);
  CHECK(undo->starts == std::vector<std::string>({"B", "A"}));
  CHECK(task.state() == TaskState::Compensating && competitor.state() == TaskState::Queued);
  engine.advanceTime(20);
  CHECK(task.state() == TaskState::Failed && competitor.state() == TaskState::Succeeded);
  CHECK(task.failures().back().code == "COMPENSATION_FAILED");
  CHECK(task.failures().back().node == "A");
  CHECK(hasEvent(task, "compensation_phase_started") && hasEvent(task, "compensation_done"));
}

void writePack(const std::filesystem::path& dir, const char* version) {
  std::filesystem::create_directories(dir / "trees");
  std::ofstream(dir / "pack.json") << json{
      {"name", "release"}, {"version", version}, {"task_types", {{"work", {{"tree", "main"}}}}}};
  std::ofstream(dir / "trees/main.xml") << tree("<AlwaysSuccess/>");
}

void testPackActivation(const std::filesystem::path& temp) {
  const auto first = temp / "first";
  const auto second = temp / "second";
  writePack(first, "1.0.0");
  writePack(second, "2.0.0");
  Engine engine;
  engine.loadPack(first.string());
  engine.loadPack(second.string());
  CHECK(!engine.activatePackVersion("release", "9.0.0"));
  CHECK(engine.activatePackVersion("release", "1.0.0"));

  TaskSpec spec;
  spec.task_type = "work";
  spec.pack_name = "release";
  auto stable = engine.submitTask(spec);
  CHECK(stable && stable.waitFor(2s) == TaskState::Succeeded);
  CHECK(stable.explain()["pack_version"] == "1.0.0");
  engine.setCanary("release", "2.0.0", 100);
  auto preview = engine.submitTask(spec);
  CHECK(preview && preview.waitFor(2s) == TaskState::Succeeded);
  CHECK(preview.explain()["pack_version"] == "2.0.0");
  CHECK(engine.activatePackVersion("release", "1.0.0"));
  auto rollback = engine.submitTask(spec);
  CHECK(rollback && rollback.waitFor(2s) == TaskState::Succeeded);
  CHECK(rollback.explain()["pack_version"] == "1.0.0");

  spec.resume_journal = preview.journal();
  CHECK(engine.checkRecoveryPack(spec.resume_journal).empty());
  auto recovering = engine.submitTask(spec);
  CHECK(recovering && recovering.waitFor(2s) == TaskState::Succeeded);
  CHECK(recovering.explain()["pack_version"] == "2.0.0");

  Engine missing;
  missing.loadPack(first.string());
  CHECK(!missing.checkRecoveryPack(spec.resume_journal).empty());
}

} // namespace

int main(int argc, char** argv) {
  CHECK(argc == 2);
  std::filesystem::path temp(argv[1]);
  std::filesystem::create_directories(temp);
  testSignals();
  testDurableOperation(temp);
  testAsyncCompensation();
  testPackActivation(temp);
  std::cout << "Device recovery and pack lifecycle tests passed\n";
}
