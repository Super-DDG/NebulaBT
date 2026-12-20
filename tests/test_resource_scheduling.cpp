#include <nebulabt/core/engine.hpp>

#include <cstdlib>
#include <iostream>
#include <map>

using namespace nebulabt;
using BT::NodeStatus;
using namespace std::chrono_literals;

#define CHECK(condition)                                                        \
  do {                                                                          \
    if (!(condition)) {                                                         \
      std::cerr << __func__ << ':' << __LINE__ << ": " #condition "\n";          \
      std::exit(1);                                                             \
    }                                                                           \
  } while (false)

namespace {

std::string tree(const std::string& body) {
  return "<root BTCPP_format=\"4\"><BehaviorTree ID=\"test\">" +
         body + "</BehaviorTree></root>";
}

TaskSpec spec(std::string id, int priority, std::vector<std::string> resources) {
  TaskSpec task;
  task.task_id = std::move(id);
  task.priority = priority;
  task.resources = std::move(resources);
  task.resource_policy = ResourcePolicy::Queue;
  return task;
}

class DeviceAction final : public NebulaAction {
public:
  BT::PortsList providedPorts() const override { return {}; }

  NodeStatus start(NebulaCtx& ctx, const Done& done) override {
    starts.push_back(ctx.taskId());
    callbacks[ctx.taskId()] = done;
    ctx.onHandoffRequested([this, id = ctx.taskId()] { stop_requests[id]++; });
    return NodeStatus::RUNNING;
  }

  // Tests access these collections only after advanceTime(0) drains the worker.
  std::vector<std::string> starts;
  std::map<std::string, Done> callbacks;
  std::map<std::string, int> stop_requests;
};

const auto deviceTree = tree("<Device/>");
const auto cooperativeTree = tree("<Sequence><Device/><YieldPoint name=\"device_idle\"/></Sequence>");
const auto instantTree = tree("<AlwaysSuccess/>");

void testPriorityAndReservations() {
  Engine engine(std::make_shared<VirtualClock>());
  const auto device = std::make_shared<DeviceAction>();
  engine.registerAction("Device", device);
  auto owner = engine.submitFromText(deviceTree, spec("owner", 0, {"base"}));
  engine.advanceTime(0);

  auto low = engine.submitFromText(deviceTree, spec("low", 1, {"base"}));
  auto high1 = engine.submitFromText(deviceTree, spec("high1", 5, {"base", "camera"}));
  auto high2 = engine.submitFromText(deviceTree, spec("high2", 5, {"base"}));
  auto camera = engine.submitFromText(instantTree, spec("camera", 0, {"camera"}));
  auto independent = engine.submitFromText(instantTree, spec("independent", 0, {"speaker"}));
  CHECK(owner && low && high1 && high2 && camera && independent);
  engine.advanceTime(0);
  CHECK(high1.state() == TaskState::Queued);
  CHECK(camera.state() == TaskState::Queued);
  CHECK(independent.state() == TaskState::Succeeded);
  CHECK(device->starts == std::vector<std::string>({"owner"}));

  device->callbacks.at("owner")(NodeStatus::SUCCESS, {});
  engine.advanceTime(0);
  CHECK(high1.state() == TaskState::Running);
  CHECK(high2.state() == TaskState::Queued);
  CHECK(camera.state() == TaskState::Queued);
  device->callbacks.at("high1")(NodeStatus::SUCCESS, {});
  engine.advanceTime(0);
  CHECK(high2.state() == TaskState::Running);
  CHECK(camera.state() == TaskState::Succeeded);
  device->callbacks.at("high2")(NodeStatus::SUCCESS, {});
  engine.advanceTime(0);
  CHECK(low.state() == TaskState::Running);
  device->callbacks.at("low")(NodeStatus::SUCCESS, {});
  engine.advanceTime(0);
  CHECK(low.state() == TaskState::Succeeded);
  CHECK(device->starts == std::vector<std::string>({"owner", "high1", "high2", "low"}));
}

void testWaiterCancelAndTimeout() {
  Engine engine(std::make_shared<VirtualClock>());
  const auto device = std::make_shared<DeviceAction>();
  engine.registerAction("Device", device);
  auto owner = engine.submitFromText(deviceTree, spec("owner", 0, {"base"}));
  engine.advanceTime(0);
  auto queued = engine.submitFromText(deviceTree, spec("queued", 4, {"base"}));
  auto timedSpec = spec("timed", 3, {"base", "camera"});
  timedSpec.timeout_ms = 50;
  auto timed = engine.submitFromText(deviceTree, timedSpec);
  auto camera = engine.submitFromText(instantTree, spec("camera", 0, {"camera"}));
  engine.advanceTime(0);
  CHECK(owner.state() == TaskState::Running);
  CHECK(queued.state() == TaskState::Queued && timed.state() == TaskState::Queued);
  CHECK(camera.state() == TaskState::Queued);
  CHECK(queued.cancel());
  engine.advanceTime(50);
  CHECK(queued.state() == TaskState::Canceled);
  CHECK(timed.state() == TaskState::Failed);
  CHECK(timed.failures().front().code == "TASK_TIMEOUT");
  CHECK(camera.state() == TaskState::Succeeded);
  CHECK(device->starts == std::vector<std::string>({"owner"}));
}

void testManualPauseAndCooperativeStop() {
  Engine engine(std::make_shared<VirtualClock>());
  const auto device = std::make_shared<DeviceAction>();
  engine.registerAction("Device", device);
  auto options = spec("run", 0, {"base"});
  options.preemptible = true;
  const auto xml = tree("<Sequence><Device/><YieldPoint name=\"safe\"/><Device/><YieldPoint/></Sequence>");
  auto run = engine.submitFromText(xml, options);
  CHECK(run);
  engine.advanceTime(0);

  CHECK(run.pause());
  engine.advanceTime(0);
  CHECK(run.state() == TaskState::Pausing && device->stop_requests.at("run") == 1);
  CHECK(run.snapshot()["wait_reason"] == "HANDOFF");
  CHECK(run.snapshot()["requested_by"] == "operator");
  engine.advanceTime(3);
  auto first = device->callbacks.at("run");
  first(NodeStatus::SUCCESS, {});
  engine.advanceTime(0);
  CHECK(run.state() == TaskState::Paused);
  CHECK(run.snapshot()["wait_reason"] == "MANUAL_RESUME");
  engine.advanceTime(4);

  auto other = engine.submitFromText(deviceTree, spec("other", 0, {"base"}));
  CHECK(other);
  engine.advanceTime(0);
  CHECK(other.state() == TaskState::Running);
  CHECK(run.resume());
  engine.advanceTime(0);
  CHECK(run.state() == TaskState::Paused);
  CHECK(run.snapshot()["wait_reason"] == "RESOURCES");
  CHECK(run.snapshot()["blocked_by"].at(0) == "other");
  engine.advanceTime(5);
  device->callbacks.at("other")(NodeStatus::SUCCESS, {});
  engine.advanceTime(0);
  CHECK(run.state() == TaskState::Running);
  CHECK(device->starts == std::vector<std::string>({"run", "other", "run"}));

  CHECK(run.cancel());
  engine.advanceTime(0);
  CHECK(run.state() == TaskState::Stopping && device->stop_requests.at("run") == 2);
  CHECK(run.snapshot()["wait_reason"] == "HANDOFF");
  engine.advanceTime(6);
  auto waiting = engine.submitFromText(instantTree, spec("after", 10, {"base"}));
  engine.advanceTime(0);
  CHECK(waiting.state() == TaskState::Queued);
  first(NodeStatus::SUCCESS, {});  // Obsolete completion cannot acknowledge the stop.
  engine.advanceTime(0);
  CHECK(run.state() == TaskState::Stopping);
  auto second = device->callbacks.at("run");
  second(NodeStatus::SUCCESS, {});
  engine.advanceTime(0);
  CHECK(run.state() == TaskState::Canceled);
  const auto times = run.snapshot().at("durations_ms");
  CHECK(times["PAUSING"] == 3 && times["PAUSED"] == 9 && times["STOPPING"] == 6);
  CHECK(waiting.state() == TaskState::Succeeded);
}

void testPreemptionNeedsAllOwners() {
  Engine engine(std::make_shared<VirtualClock>());
  const auto device = std::make_shared<DeviceAction>();
  engine.registerAction("Device", device);
  auto base = spec("base", 1, {"base"});
  base.preemptible = true;
  auto a = engine.submitFromText(cooperativeTree, base);
  auto b = engine.submitFromText(deviceTree, spec("camera", 0, {"camera"}));
  engine.advanceTime(0);
  auto both = spec("both", 10, {"base", "camera"});
  both.resource_policy = ResourcePolicy::Preempt;
  auto winner = engine.submitFromText(deviceTree, both);
  CHECK(a && b && winner);
  engine.advanceTime(0);
  CHECK(a.state() == TaskState::Running && b.state() == TaskState::Running);
  CHECK(winner.state() == TaskState::Queued);
  CHECK(device->stop_requests.empty());

  device->callbacks.at("camera")(NodeStatus::SUCCESS, {});
  engine.advanceTime(0);
  CHECK(a.state() == TaskState::Pausing && winner.state() == TaskState::Queued);
  CHECK(a.snapshot()["requested_by"] == "both");
  CHECK(device->stop_requests.at("base") == 1);
  device->callbacks.at("base")(NodeStatus::SUCCESS, {});
  engine.advanceTime(0);
  CHECK(a.state() == TaskState::Paused && winner.state() == TaskState::Running);
  device->callbacks.at("both")(NodeStatus::SUCCESS, {});
  engine.advanceTime(0);
  CHECK(a.state() == TaskState::Succeeded && winner.state() == TaskState::Succeeded);
}

void testRunningTimeoutKeepsLease() {
  Engine engine(std::make_shared<VirtualClock>());
  const auto device = std::make_shared<DeviceAction>();
  engine.registerAction("Device", device);
  auto timed = spec("timed", 0, {"base"});
  timed.preemptible = true;
  timed.timeout_ms = 20;
  auto owner = engine.submitFromText(cooperativeTree, timed);
  auto next = engine.submitFromText(instantTree, spec("next", 0, {"base"}));
  CHECK(owner && next);
  engine.advanceTime(20);
  CHECK(owner.state() == TaskState::Stopping && next.state() == TaskState::Queued);
  CHECK(owner.failures().front().code == "TASK_TIMEOUT");
  device->callbacks.at("timed")(NodeStatus::SUCCESS, {});
  engine.advanceTime(0);
  CHECK(owner.state() == TaskState::Failed && next.state() == TaskState::Succeeded);
}

void testPausedTimeoutReacquiresForCompensation() {
  Engine engine(std::make_shared<VirtualClock>());
  const auto device = std::make_shared<DeviceAction>();
  engine.registerAction("Device", device);
  class Compensation final : public NebulaAction {
  public:
    BT::PortsList providedPorts() const override { return {}; }
    NodeStatus start(NebulaCtx&, const Done&) override {
      ++calls;
      return NodeStatus::SUCCESS;
    }
    int calls = 0;
  };
  auto compensated = std::make_shared<Compensation>();
  engine.registerAction("Compensate", compensated);
  auto timed = spec("timed", 0, {"base"});
  timed.preemptible = true;
  timed.timeout_ms = 20;
  auto run = engine.submitFromText(tree("<Sequence>"
      "<Compensable id=\"undo\"><AlwaysSuccess/><Compensate/></Compensable>"
      "<Device/><YieldPoint/></Sequence>"), timed);
  CHECK(run);
  engine.advanceTime(0);
  CHECK(run.pause());
  engine.advanceTime(0);
  device->callbacks.at("timed")(NodeStatus::SUCCESS, {});
  engine.advanceTime(0);
  CHECK(run.state() == TaskState::Paused);

  auto other = engine.submitFromText(deviceTree, spec("other", 0, {"base"}));
  engine.advanceTime(20);
  CHECK(run.state() == TaskState::Stopping && other.state() == TaskState::Running);
  CHECK(run.snapshot()["wait_reason"] == "RESOURCES");
  CHECK(compensated->calls == 0);
  CHECK(!run.cancel());
  device->callbacks.at("other")(NodeStatus::SUCCESS, {});
  engine.advanceTime(0);
  CHECK(run.state() == TaskState::Failed && other.state() == TaskState::Succeeded);
  CHECK(compensated->calls == 1);
  CHECK(device->starts == std::vector<std::string>({"timed", "other"}));
}

void testUnsafeYieldPlacementAndShutdown() {
  Engine engine;
  auto options = spec("unsafe", 0, {"base"});
  options.preemptible = true;
  CHECK(!engine.submitFromText(instantTree, options));
  const auto unsafe = tree("<Parallel success_count=\"2\" failure_count=\"1\">"
                           "<YieldPoint/><AlwaysSuccess/></Parallel>");
  CHECK(!engine.submitFromText(unsafe, options));
  CHECK(!engine.validate(unsafe).empty());

  const auto device = std::make_shared<DeviceAction>();
  TaskHandle owner, queued;
  {
    Engine temporary(std::make_shared<VirtualClock>());
    temporary.registerAction("Device", device);
    owner = temporary.submitFromText(cooperativeTree, options);
    queued = temporary.submitFromText(deviceTree, spec("waiter", 0, {"base"}));
    temporary.advanceTime(0);
    CHECK(owner.state() == TaskState::Running && queued.state() == TaskState::Queued);
  }
  CHECK(owner.state() == TaskState::Canceled && queued.state() == TaskState::Canceled);
  CHECK(owner.snapshot()["outcome_code"] == "ENGINE_SHUTDOWN");
  CHECK(device->starts == std::vector<std::string>({"unsafe"}));
}

} // namespace

int main() {
  testPriorityAndReservations();
  testWaiterCancelAndTimeout();
  testManualPauseAndCooperativeStop();
  testPreemptionNeedsAllOwners();
  testRunningTimeoutKeepsLease();
  testPausedTimeoutReacquiresForCompensation();
  testUnsafeYieldPlacementAndShutdown();
  std::cout << "Resource scheduling tests passed\n";
}
