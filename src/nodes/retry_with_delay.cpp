#include "nebulabt/nodes/retry_with_delay.hpp"

#include "nebulabt/core/scheduler.hpp"
#include "core/engine_core.hpp"

#include <algorithm>
#include <chrono>

namespace nebulabt {

RetryWithDelayNode::RetryWithDelayNode(const std::string& name,
                                       const BT::NodeConfig& config,
                                       Scheduler* scheduler, WakeFn wake,
                                       detail::EngineCore* core)
  : BT::DecoratorNode(name, config), scheduler_(scheduler),
    wake_(std::move(wake)), core_(core) {}

Scheduler::TimerId RetryWithDelayNode::scheduleDelay(const std::string& task_id,
                                                     std::chrono::milliseconds delay,
                                                     Scheduler::Job job) {
  if (core_) {
    return core_->scheduleTaskTimer(task_id, {delay, std::move(job)});
  }
  return scheduler_->schedule({delay, std::move(job)});
}

BT::PortsList RetryWithDelayNode::providedPorts() {
  return {
    BT::InputPort<int>("attempts", 1,
        "总执行次数上限(含首次;子节点每次失败消耗一次)"),
    BT::InputPort<int>("delay_ms", 0, "两次尝试之间的延时(毫秒)"),
    BT::InputPort<int>("budget_ms", 0,
        "重试墙钟预算(毫秒),0 = 不限;次数与时间任一用尽即失败"),
  };
}

std::string RetryWithDelayNode::taskIdFromBlackboard() const {
  std::string taskId;
  if (auto bb = config().blackboard) {
    (void)bb->get("@task_id", taskId);
  }
  return taskId;
}

BT::NodeStatus RetryWithDelayNode::tick() {
  if (status() == BT::NodeStatus::IDLE) {
    attempts_left_ = getInput<int>("attempts").value_or(1);
    budget_start_ = scheduler_->nowMs();
  }

  const int budgetMs = getInput<int>("budget_ms").value_or(0);
  const auto elapsedMs = scheduler_->nowMs() - budget_start_;
  if (waiting_) {
    if (budgetMs > 0 && elapsedMs >= static_cast<uint64_t>(budgetMs)) {
      halt();
      return BT::NodeStatus::FAILURE;
    }
    if (*waiting_) return BT::NodeStatus::RUNNING;
    waiting_.reset();
    timer_ = 0;
  }

  const auto childStatus = child()->executeTick();
  if (childStatus != BT::NodeStatus::FAILURE) return childStatus;

  resetChild();
  const auto used = scheduler_->nowMs() - budget_start_;
  if (--attempts_left_ <= 0 ||
      (budgetMs > 0 && used >= static_cast<uint64_t>(budgetMs))) {
    return BT::NodeStatus::FAILURE;
  }

  auto delay = std::max(0, getInput<int>("delay_ms").value_or(0));
  if (budgetMs > 0) delay = std::min(delay, budgetMs - static_cast<int>(used));
  waiting_ = std::make_shared<bool>(true);
  const auto taskId = taskIdFromBlackboard();
  timer_ = scheduleDelay(taskId, std::chrono::milliseconds(delay),
      [waiting = waiting_, wake = wake_, taskId] {
        *waiting = false;
        wake(taskId);
      });
  if (!timer_) {
    waiting_.reset();
    throw BT::RuntimeError("RetryWithDelay: scheduler timer capacity exhausted");
  }
  return BT::NodeStatus::RUNNING;
}

void RetryWithDelayNode::halt() {
  if (timer_) {
    if (core_) core_->cancelTaskTimer(taskIdFromBlackboard(), timer_);
    else scheduler_->cancelTimer(timer_);
  }
  timer_ = 0;
  waiting_.reset();
  attempts_left_ = 0;
  DecoratorNode::halt();
}

} // namespace nebulabt
