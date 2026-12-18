#pragma once
/// BridgeNode —— NebulaAction 与 BT.CPP 的桥(engine 内部)。
///
/// 端口声明来自 action 实例(运行期),经
///   factory.registerNodeType<BridgeNode>(id, ports, action, core)
/// 注册(BT.CPP 4.x 支持显式传 PortsList)。
///
/// 线程模型:onStart/onRunning 只在调度线程执行;done 可在任意线程调用,
/// 结果写入本次激活的 Slot，完成或 halt 后旧回调自动失效。

#include "nebulabt/core/scheduler.hpp"
#include "nebulabt/sdk/action.hpp"
#include <behaviortree_cpp/action_node.h>
#include <memory>
#include <string>

namespace nebulabt {
namespace detail {

struct EngineCore;
struct TaskContext;

class BridgeNode : public BT::StatefulActionNode {
public:
  BridgeNode(const std::string& name, const BT::NodeConfig& config,
             NebulaActionPtr action, EngineCore* core);

  static BT::PortsList providedPorts();

  BT::NodeStatus onStart() override;
  BT::NodeStatus onRunning() override;
  void onHalted() override;

private:
  struct PendingResult;
  struct Slot;
  std::unique_ptr<PendingResult> takePending();
  void clearPending();
  void maybeAutoRecordFailure();
  void initCtx();
  Done makeDone();
  BT::NodeStatus startAction();
  bool persistOperation(const char* event, const TaskContext& task,
                        const nlohmann::json& result = nullptr);

  NebulaActionPtr action_;
  EngineCore* core_;
  std::shared_ptr<Slot> slot_;
  std::unique_ptr<NebulaCtx> ctx_;
  std::weak_ptr<TaskContext> task_;
  std::string operation_id_;
  Scheduler::TimerId timer_ = 0;
  bool async_active_ = false;  // 本次激活以 RUNNING 返回,等待 done(pending_async 计数内)
  size_t failCountAtStart_ = 0;
};

} // namespace detail
} // namespace nebulabt
