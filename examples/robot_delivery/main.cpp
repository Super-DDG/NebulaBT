// ============================================================================
// robot_delivery:M1 试金石示例
//
// 演示一个典型的"拣选-递送"业务流程(常见于机器人/物流场景),验收两个目标:
//   1. 零复制:静态行为树 XML 中,"导航+检测+确认"这类子树按地点复制多份
//      是常见反模式;这里收敛为 1 份,由 ForEach 数据驱动。
//      地点清单是运行时数据(PlanLocations 输出),不是 XML 里的硬编码 case。
//   2. 失败可解释:每一步失败都有结构化记录,explain() 直接还原
//      "这单为什么失败/为什么跑了 N 次抓取"。
//
// 两个场景:
//   A. 递送水瓶(在 shelf_b):shelf_a 没找到 -> 跳过 -> shelf_b 找到
//      -> 抓取失败 2 次 -> 第 3 次成功 -> 递交。
//      终态 SUCCEEDED,explain 里有 2 条 GRASP_FAILED。
//   B. 递送不存在的物品:所有地点未找到 -> NOT_FOUND -> FAILED。
//
// 真实项目中 NavigateTo/DetectItem/GraspItem 等节点内部对接具体系统的
// Action/RPC;此处用 MockWorld 模拟,业务树与节点逻辑不变。
// ============================================================================

#include <nebulabt/core/engine.hpp>
#include <nebulabt/sdk/action.hpp>

#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace nebulabt;

// ---------------------------------------------------------------------------
// MockWorld:模拟能力层(真实项目中是各系统的 Adapter)
// ---------------------------------------------------------------------------
struct MockWorld {
  std::set<std::string> reachable{"shelf_a", "shelf_b", "handover_point"};
  // 地点 -> (物品提示词 -> 数量)
  std::map<std::string, std::map<std::string, int>> vision;
  int grasp_fail_times = 0;  // 前 N 次抓取失败(演示重试挽回)
  int grasp_attempts = 0;
  int handover_fail_times = 0;  // 前 N 次递交失败(演示检查点恢复)
  int handover_attempts = 0;
  std::promise<Done>* paused_navigation = nullptr;
  std::promise<Done>* paused_grasp = nullptr;

  int countAt(const std::string& loc, const std::string& prompt) const {
    auto it = vision.find(loc);
    if (it == vision.end()) return 0;
    auto pit = it->second.find(prompt);
    return pit == it->second.end() ? 0 : pit->second;
  }

  void reset() {
    grasp_attempts = 0;
    grasp_fail_times = 0;
    handover_attempts = 0;
    handover_fail_times = 0;
  }
};

// ---------------------------------------------------------------------------
// 业务节点:每个都是"一段业务逻辑",不感知 tick/线程/轮询
// ---------------------------------------------------------------------------

// 前置检查(真实项目:各 Adapter 存活状态)
class CheckAdapters : public NebulaAction {
public:
  BT::PortsList providedPorts() const override { return {}; }
  BT::NodeStatus start(NebulaCtx&, const Done&) override {
    return BT::NodeStatus::SUCCESS;
  }
};

// 物品名 -> 视觉提示词(真实项目中通常来自配置表)
class ResolveItem : public NebulaAction {
public:
  BT::PortsList providedPorts() const override {
    return {
      BT::InputPort<std::string>("target_item"),
      BT::OutputPort<std::string>("prompt"),
      BT::OutputPort<std::string>("display_name"),
    };
  }
  BT::NodeStatus start(NebulaCtx& ctx, const Done&) override {
    const std::string item = ctx.in<std::string>("target_item");
    std::string prompt, displayName;
    if (item == "water_bottle") {
      prompt = "water bottle";
      displayName = "water bottle";
    } else if (item == "toy_duck") {
      prompt = "toy duck";
      displayName = "toy duck";
    } else {
      ctx.fail("UNKNOWN_ITEM", "no prompt mapping for item: " + item);
      return BT::NodeStatus::FAILURE;
    }
    ctx.out("prompt", prompt);
    ctx.out("display_name", displayName);
    return BT::NodeStatus::SUCCESS;
  }
};

// 目标地点 -> 候选地点清单(数据驱动,替代原 XML 里的 SwitchN 硬编码 case)
class PlanLocations : public NebulaAction {
public:
  BT::PortsList providedPorts() const override {
    return {
      BT::InputPort<std::string>("target_location"),
      BT::OutputPort<std::vector<std::string>>("locations"),
    };
  }
  BT::NodeStatus start(NebulaCtx& ctx, const Done&) override {
    const std::string loc = ctx.in<std::string>("target_location");
    std::vector<std::string> locations;
    if (loc == "shelf_a" || loc == "shelf_b") {
      locations = {loc};                     // 指定地点:只去一处
    } else {
      locations = {"shelf_a", "shelf_b"};    // 空/未知:依次尝试
    }
    ctx.out("locations", locations);
    return BT::NodeStatus::SUCCESS;
  }
};

// 导航(异步:发起后 RUNNING,完成回调唤醒)
class NavigateTo : public NebulaAction {
public:
  explicit NavigateTo(std::shared_ptr<MockWorld> world) : world_(std::move(world)) {}
  BT::PortsList providedPorts() const override {
    return { BT::InputPort<std::string>("point_id") };
  }
  BT::NodeStatus start(NebulaCtx& ctx, const Done& done) override {
    const std::string pointId = ctx.in<std::string>("point_id");
    if (!world_->reachable.count(pointId)) {
      ctx.fail("NAV_POINT_UNKNOWN", "unknown navigation point: " + pointId);
      return BT::NodeStatus::FAILURE;
    }
    if (world_->paused_navigation) {
      world_->paused_navigation->set_value(done);
      return BT::NodeStatus::RUNNING;
    }
    std::thread([done] {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      done(BT::NodeStatus::SUCCESS, {});
    }).detach();
    return BT::NodeStatus::RUNNING;
  }

private:
  std::shared_ptr<MockWorld> world_;
};

// 视觉检测(同步)
class DetectItem : public NebulaAction {
public:
  explicit DetectItem(std::shared_ptr<MockWorld> world) : world_(std::move(world)) {}
  BT::PortsList providedPorts() const override {
    return {
      BT::InputPort<std::string>("loc"),
      BT::InputPort<std::string>("prompt"),
      BT::OutputPort<int>("count"),
      BT::OutputPort<std::string>("first_id"),
    };
  }
  BT::NodeStatus start(NebulaCtx& ctx, const Done&) override {
    const int count = world_->countAt(ctx.in<std::string>("loc"),
                                      ctx.in<std::string>("prompt"));
    ctx.out("count", count);
    ctx.out("first_id", count > 0 ? ctx.in<std::string>("prompt") + "#1" : "");
    return BT::NodeStatus::SUCCESS;
  }

private:
  std::shared_ptr<MockWorld> world_;
};

// 确认本地点找到(找不到则失败,由 ForEach continue_on_failure 跳到下一地点)
class RequireFound : public NebulaAction {
public:
  BT::PortsList providedPorts() const override {
    return {
      BT::InputPort<int>("count"),
      BT::InputPort<std::string>("display_name"),
      BT::InputPort<std::string>("loc"),
    };
  }
  BT::NodeStatus start(NebulaCtx& ctx, const Done&) override {
    if (ctx.in<int>("count", 0) <= 0) {
      ctx.fail("NOT_FOUND", "no " + ctx.in<std::string>("display_name") +
                                " at " + ctx.in<std::string>("loc"));
      return BT::NodeStatus::FAILURE;
    }
    return BT::NodeStatus::SUCCESS;
  }
};

// 全部地点搜完后的最终确认
class AssertFound : public NebulaAction {
public:
  BT::PortsList providedPorts() const override {
    return {
      BT::InputPort<int>("count"),
      BT::InputPort<std::string>("display_name"),
    };
  }
  BT::NodeStatus start(NebulaCtx& ctx, const Done&) override {
    if (ctx.in<int>("count", 0) <= 0) {
      ctx.fail("NOT_FOUND", "searched all locations, " +
                                ctx.in<std::string>("display_name") +
                                " not found");
      return BT::NodeStatus::FAILURE;
    }
    return BT::NodeStatus::SUCCESS;
  }
};

// 抓取(异步;演示前 N 次失败由 RetryWithDelay 挽回)
class GraspItem : public NebulaAction {
public:
  explicit GraspItem(std::shared_ptr<MockWorld> world) : world_(std::move(world)) {}
  BT::PortsList providedPorts() const override {
    return { BT::InputPort<std::string>("object_id") };
  }
  BT::NodeStatus start(NebulaCtx& ctx, const Done& done) override {
    const int attempt = ++world_->grasp_attempts;
    if (world_->paused_grasp) {
      world_->paused_grasp->set_value(done);
      return BT::NodeStatus::RUNNING;
    }
    if (attempt <= world_->grasp_fail_times) {
      ctx.fail("GRASP_FAILED",
               "gripper timeout, attempt " + std::to_string(attempt));
      std::thread([done] {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        done(BT::NodeStatus::FAILURE, {});
      }).detach();
    } else {
      std::thread([done] {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        done(BT::NodeStatus::SUCCESS, {});
      }).detach();
    }
    return BT::NodeStatus::RUNNING;
  }

private:
  std::shared_ptr<MockWorld> world_;
};

// 递交(异步;可注入失败,演示"递交段失败 -> 带检查点恢复重跑")
class HandoverItem : public NebulaAction {
public:
  explicit HandoverItem(std::shared_ptr<MockWorld> world) : world_(std::move(world)) {}
  BT::PortsList providedPorts() const override { return {}; }
  BT::NodeStatus start(NebulaCtx& ctx, const Done& done) override {
    const int attempt = ++world_->handover_attempts;
    if (attempt <= world_->handover_fail_times) {
      ctx.fail("HANDOVER_FAILED", "receiver not ready, attempt " +
                                      std::to_string(attempt));
      std::thread([done] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        done(BT::NodeStatus::FAILURE, {});
      }).detach();
    } else {
      std::thread([done] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        done(BT::NodeStatus::SUCCESS, {});
      }).detach();
    }
    return BT::NodeStatus::RUNNING;
  }

private:
  std::shared_ptr<MockWorld> world_;
};

// TTS 播报(同步)
class Speak : public NebulaAction {
public:
  BT::PortsList providedPorts() const override {
    return { BT::InputPort<std::string>("text") };
  }
  BT::NodeStatus start(NebulaCtx& ctx, const Done&) override {
    std::cout << "  [TTS] " << ctx.in<std::string>("text") << "\n";
    return BT::NodeStatus::SUCCESS;
  }
};

// ---------------------------------------------------------------------------
// 业务树:搜寻段 1 份定义,由 ForEach 按数据驱动 N 次(对比常见的 4 份复制)
// ---------------------------------------------------------------------------


// ---------------------------------------------------------------------------
// 场景驱动
// ---------------------------------------------------------------------------
// 最近一次任务的事件日志(场景 C 用作 resume_journal)
static nlohmann::json lastJournal = nlohmann::json::array();

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::cerr << "CHECK failed: " #cond " (line " << __LINE__ << ")\n";     \
      std::cout << "\nrobot_delivery FAILED\n";                                \
      std::exit(1);                                                            \
    }                                                                          \
  } while (0)

static TaskSpec deliverySpec(const std::string& item, const std::string& location,
                             int graspRetry) {
  TaskSpec spec;
  spec.task_type = "DELIVER_ORDER";
  spec.params["target_item"] = item;
  spec.params["target_location"] = location;
  spec.params["grasp_retry"] = graspRetry;
  return spec;
}

static TaskState runDelivery(Engine& engine, const std::string& item,
                             const std::string& location, int graspRetry,
                             nlohmann::json resumeJournal = nlohmann::json::array()) {
  auto spec = deliverySpec(item, location, graspRetry);
  spec.resume_journal = std::move(resumeJournal);
  auto task = engine.submitTask(spec);
  CHECK(bool(task));
  const TaskState state = task.wait();

  std::cout << "  state: " << toString(state) << "\n";
  std::cout << "  failures:\n";
  for (const auto& f : task.failures()) {
    std::cout << "    - [" << f.code << "] " << f.node << ": " << f.message
              << "\n";
  }
  // 供恢复场景使用:整体事件日志(submitted/started/checkpoint/finished)
  nlohmann::json j = nlohmann::json::array();
  for (const auto& e : task.journal()) {
    j.push_back(e);
  }
  lastJournal = std::move(j);
  return state;
}


struct HandoffDemo {
  std::promise<void> driving;
  std::promise<Done> stopRequest;
  std::promise<Done> charging;
  int navigation_starts = 0;
  bool charged = false;
};

class DriveToPickup : public NebulaAction {
public:
  explicit DriveToPickup(std::shared_ptr<HandoffDemo> demo) : demo_(std::move(demo)) {}
  BT::PortsList providedPorts() const override {
    return {BT::OutputPort<bool>("arrived")};
  }

  BT::NodeStatus start(NebulaCtx& ctx, const Done& done) override {
    if (++demo_->navigation_starts == 1) {
      demo_->driving.set_value();
      ctx.onHandoffRequested([demo = demo_, done] {
        // A real adapter would send stop to the navigation module here and call
        // Done after the module confirms the stopped operation.
        demo->stopRequest.set_value(done);
      });
      return BT::NodeStatus::RUNNING;
    }
    if (!demo_->charged) {
      ctx.fail("BATTERY_LOW", "navigation cannot resume before charging is complete");
      return BT::NodeStatus::FAILURE;
    }
    ctx.out("arrived", true);
    return BT::NodeStatus::SUCCESS;
  }

private:
  std::shared_ptr<HandoffDemo> demo_;
};

class RechargeBattery : public NebulaAction {
public:
  explicit RechargeBattery(std::shared_ptr<HandoffDemo> demo) : demo_(std::move(demo)) {}
  BT::PortsList providedPorts() const override { return {}; }

  BT::NodeStatus start(NebulaCtx&, const Done& done) override {
    demo_->charging.set_value(done);
    return BT::NodeStatus::RUNNING;
  }

private:
  std::shared_ptr<HandoffDemo> demo_;
};

static void configureEngine(Engine& engine, const std::shared_ptr<MockWorld>& world,
                            const std::string& packDir,
                            std::shared_ptr<HandoffDemo> demo = std::make_shared<HandoffDemo>()) {
  engine.registerAction("DriveToPickup", std::make_shared<DriveToPickup>(demo));
  engine.registerAction("RechargeBattery", std::make_shared<RechargeBattery>(demo));
  engine.registerAction("CheckAdapters", std::make_shared<CheckAdapters>());
  engine.registerAction("ResolveItem", std::make_shared<ResolveItem>());
  engine.registerAction("PlanLocations", std::make_shared<PlanLocations>());
  engine.registerAction("NavigateTo", std::make_shared<NavigateTo>(world));
  engine.registerAction("DetectItem", std::make_shared<DetectItem>(world));
  engine.registerAction("RequireFound", std::make_shared<RequireFound>());
  engine.registerAction("AssertFound", std::make_shared<AssertFound>());
  engine.registerAction("GraspItem", std::make_shared<GraspItem>(world));
  engine.registerAction("HandoverItem", std::make_shared<HandoverItem>(world));
  engine.registerAction("Speak", std::make_shared<Speak>());

  engine.setLogger([](LogLevel, const std::string& msg) {
    std::cout << "  [engine] " << msg << "\n";
  });

  // M3:树包加载即全量校验(树可解析 + schema 数据流);任务按 task_type
  // 从 pack 解析树文件与默认策略(schema/timeout),不再内嵌 XML
  engine.loadPack(packDir);
}

int main(int argc, char** argv) {
  const std::string packDir = argc > 1 ? argv[1] : ROBOT_DELIVERY_PACK_DIR;
  const std::string handoffPackDir = argc > 2 ? argv[2] : ROBOT_HANDOFF_PACK_DIR;
  auto world = std::make_shared<MockWorld>();
  Engine engine;
  configureEngine(engine, world, packDir);

  // 场景 A:递送水瓶(实际在 shelf_b);shelf_a 未找到被跳过,抓取失败 2 次后挽回
  std::cout << "=== Scenario A: deliver water_bottle (grasp fails twice) ===\n";
  world->vision["shelf_b"]["water bottle"] = 2;
  world->grasp_fail_times = 2;
  const TaskState stateA = runDelivery(engine, "water_bottle", "", 5);

  // 场景 B:递送不存在的物品:所有地点 NOT_FOUND -> FAILED
  std::cout << "\n=== Scenario B: deliver toy_duck (does not exist) ===\n";
  world->reset();
  const TaskState stateB = runDelivery(engine, "toy_duck", "", 3);

  // 场景 C(M2):递交段失败 -> 带 journal 恢复重跑
  // 第一轮:搜寻/抓取正常,递交时"接收人没准备好" -> FAILED
  std::cout << "\n=== Scenario C: handover fails, then resume from journal ===\n";
  world->reset();
  world->vision["shelf_b"]["water bottle"] = 2;
  world->handover_fail_times = 1;
  const int graspsBefore = 0;
  const TaskState stateC1 = runDelivery(engine, "water_bottle", "", 3);
  const int graspsAfterRun1 = world->grasp_attempts;
  CHECK(graspsAfterRun1 > graspsBefore);

  // 第二轮:同一棵树 + 上一轮 journal -> search_done/grasp_done 检查点命中,
  // 搜寻与抓取整体跳过(黑板快照恢复),只重跑递交段 -> SUCCEEDED
  Engine restarted;
  configureEngine(restarted, world, packDir);
  const TaskState stateC2 = runDelivery(restarted, "water_bottle", "", 3, lastJournal);
  CHECK(world->grasp_attempts == graspsAfterRun1);  // 抓取没有重复执行!

  using namespace std::chrono_literals;
  std::cout << "\n=== Scenario D: navigation timeout, then late response ===\n";
  std::promise<Done> navigation;
  auto navigationResult = navigation.get_future();
  world->paused_navigation = &navigation;
  Engine faults(std::make_shared<VirtualClock>());
  configureEngine(faults, world, packDir);
  auto timeout = deliverySpec("water_bottle", "shelf_b", 3);
  timeout.timeout_ms = 1000;
  auto navTask = faults.submitTask(timeout);
  CHECK(bool(navTask));
  CHECK(navigationResult.wait_for(2s) == std::future_status::ready);
  faults.advanceTime(1000);
  CHECK(navTask.state() == TaskState::Failed);
  CHECK(navTask.failures().front().code == "TASK_TIMEOUT");
  navigationResult.get()(BT::NodeStatus::SUCCESS, {});
  world->paused_navigation = nullptr;

  std::cout << "\n=== Scenario E: operator cancels, then grasp returns late ===\n";
  std::promise<Done> grasp;
  auto graspResult = grasp.get_future();
  world->paused_grasp = &grasp;
  auto canceled = faults.submitTask(deliverySpec("water_bottle", "shelf_b", 3));
  CHECK(bool(canceled));
  CHECK(graspResult.wait_for(2s) == std::future_status::ready);
  CHECK(canceled.cancel());
  CHECK(canceled.waitFor(2s) == TaskState::Canceled);
  graspResult.get()(BT::NodeStatus::SUCCESS, {});
  faults.advanceTime(0);
  CHECK(canceled.state() == TaskState::Canceled);
  world->paused_grasp = nullptr;

  std::cout << "\n=== Scenario F: low battery triggers recharge and delivery resumes ===\n";
  auto handoff = std::make_shared<HandoffDemo>();
  auto deliveryWorld = std::make_shared<MockWorld>();
  Engine fleet(std::make_shared<VirtualClock>());
  configureEngine(fleet, deliveryWorld, packDir, handoff);
  fleet.loadPack(handoffPackDir);
  auto driving = handoff->driving.get_future();
  auto stopRequest = handoff->stopRequest.get_future();
  auto charging = handoff->charging.get_future();
  TaskSpec delivery;
  delivery.task_type = "DELIVERY_WITH_HANDOFF";
  delivery.resources = {"drive_base"};
  delivery.preemptible = true;
  auto delivering = fleet.submitTask(delivery);
  CHECK(bool(delivering));
  CHECK(driving.wait_for(2s) == std::future_status::ready);

  TaskSpec recharge;
  recharge.task_type = "RECHARGE_BATTERY";
  recharge.resources = {"drive_base"};
  recharge.resource_policy = ResourcePolicy::Preempt;
  recharge.priority = 100;
  auto recharging = fleet.submitTask(recharge);
  CHECK(bool(recharging));
  CHECK(stopRequest.wait_for(2s) == std::future_status::ready);
  CHECK(delivering.state() == TaskState::Pausing);
  CHECK(recharging.state() == TaskState::Queued);
  CHECK(charging.wait_for(0ms) == std::future_status::timeout);
  std::cout << "  [drive_base] stop requested; recharge waits for acknowledgement\n";

  stopRequest.get()(BT::NodeStatus::SUCCESS, {{"arrived", false}});
  CHECK(charging.wait_for(2s) == std::future_status::ready);
  CHECK(delivering.state() == TaskState::Paused);
  CHECK(recharging.state() == TaskState::Running);
  std::cout << "  [drive_base] stop acknowledged; recharge owns the base\n";

  handoff->charged = true;
  charging.get()(BT::NodeStatus::SUCCESS, {});
  CHECK(recharging.waitFor(2s) == TaskState::Succeeded);
  CHECK(delivering.waitFor(2s) == TaskState::Succeeded);
  CHECK(handoff->navigation_starts == 2);
  CHECK(deliveryWorld->grasp_attempts == 1);
  std::cout << "  [drive_base] delivery resumed and picked up the item once\n";

  const bool ok = (stateA == TaskState::Succeeded) &&
                  (stateB == TaskState::Failed) &&
                  (stateC1 == TaskState::Failed) &&
                  (stateC2 == TaskState::Succeeded);
  std::cout << "\nrobot_delivery " << (ok ? "PASSED" : "FAILED") << "\n";
  return ok ? 0 : 1;
}
