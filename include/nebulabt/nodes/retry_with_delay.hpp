#pragma once
/// RetryWithDelay:失败重试 + 尝试间延时(M1 策略原语之一)。
///
/// BT.CPP 4.9 内置的 RetryUntilSuccessful 没有尝试间延时;
/// 对接真实系统的重试(RPC/机械臂/导航)几乎都需要退避间隔。
///
/// 语义(attempts = 总执行次数,与 BT.CPP RetryNode 一致):
/// - 子节点 SUCCESS / RUNNING -> 原样返回
/// - 子节点 FAILURE -> 剩余次数 > 0:延时 delay_ms 后重新 tick 子节点,
///   期间返回 RUNNING;次数用尽:返回 FAILURE
/// - 与 BT.CPP Timeout/装饰器自由组合

#include "nebulabt/core/scheduler.hpp"
#include <behaviortree_cpp/decorator_node.h>
#include <chrono>
#include <cstdint>
#include <memory>
#include <functional>
#include <string>

namespace nebulabt {

class Scheduler;
namespace detail { struct EngineCore; }

class RetryWithDelayNode : public BT::DecoratorNode {
public:
  /// wake(task_id):由 Engine 注入,延时到期后唤醒对应任务
  using WakeFn = std::function<void(const std::string& task_id)>;

  /// core 非空时,延时定时器经引擎登记(任务级 pending_wakes 计数,
  /// 供兜底 tick 判断"无待决事件");为空时退化为裸调度器定时器
  RetryWithDelayNode(const std::string& name, const BT::NodeConfig& config,
                     Scheduler* scheduler, WakeFn wake,
                     detail::EngineCore* core = nullptr);

  static BT::PortsList providedPorts();

  BT::NodeStatus tick() override;
  void halt() override;

private:
  std::string taskIdFromBlackboard() const;
  Scheduler::TimerId scheduleDelay(const std::string& task_id,
                                   std::chrono::milliseconds delay,
                                   Scheduler::Job job);
  /// 子节点失败后回填 FailureRecord.attempt(M11)
  void annotateChildFailure(int attempt_no);

  Scheduler* scheduler_;
  WakeFn wake_;
  detail::EngineCore* core_ = nullptr;
  int attempts_left_ = 0;
  int attempts_total_ = 0;
  uint64_t budget_start_ = 0;
  uint64_t timer_ = 0;
  std::shared_ptr<bool> waiting_;
};

} // namespace nebulabt
