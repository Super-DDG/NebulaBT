#include "bridge_node.hpp"

#include "engine_core.hpp"
#include <behaviortree_cpp/blackboard.h>
#include <behaviortree_cpp/basic_types.h>

namespace nebulabt {
namespace detail {

namespace {

// result 中的保留键 __fail_code/__fail_message → 结构化失败(M8):
// done 回调在任意线程执行时无法安全访问 ctx;携带保留键即可让桥在
// 调度线程内代记失败——异步包装器(如 LlmDecision)的校验逻辑
// 只依赖捕获副本,零 ctx 访问,天然线程安全
void extractFailKeys(NebulaCtx& ctx, nlohmann::json* result) {
  if (result == nullptr || !result->is_object()) {
    return;
  }
  auto it = result->find("__fail_code");
  if (it != result->end() && it->is_string()) {
    ctx.fail(it->get<std::string>(),
             result->value("__fail_message", std::string()));
    result->erase("__fail_code");
    result->erase("__fail_message");
  }
}

// result(json)中的键按端口类型写回 Output 端口
void writeResultToOutputs(BT::TreeNode& node, const BT::PortsList& ports,
                          const nlohmann::json& result) {
  for (const auto& [port_name, info] : ports) {
    // 拷贝成普通局部:clang 拒绝 lambda 捕获结构化绑定(GCC 扩展)
    const std::string name(port_name);
    if (info.direction() == BT::PortDirection::INPUT || !result.contains(name)) {
      continue;
    }
    const auto& out = static_cast<const BT::TreeNode&>(node).config().output_ports;
    if (!out.count(name)) continue;
    const auto& value = result.at(name);
    const auto write = [&](const auto& typed) {
      if (auto status = node.setOutput(name, typed); !status) {
        throw BT::RuntimeError(status.error());
      }
    };
    const auto& type = info.type();
    if (type == typeid(std::string)) {
      write(value.get<std::string>());
    } else if (type == typeid(double)) {
      write(value.get<double>());
    } else if (type == typeid(int)) {
      write(value.get<int>());
    } else if (type == typeid(int64_t)) {
      write(value.get<int64_t>());
    } else if (type == typeid(bool)) {
      write(value.get<bool>());
    } else if (type == typeid(nlohmann::json)) {
      write(value);
    } else if (type == typeid(std::vector<std::string>)) {
      write(value.get<std::vector<std::string>>());
    } else {
      write(value.dump());
    }
  }
}

} // namespace

BridgeNode::BridgeNode(const std::string& name, const BT::NodeConfig& config,
                       NebulaActionPtr action, EngineCore* core)
  : BT::StatefulActionNode(name, config), action_(std::move(action)), core_(core) {}

BT::PortsList BridgeNode::providedPorts() { return {}; }

struct BridgeNode::PendingResult {
  BT::NodeStatus status;
  nlohmann::json result;
};

struct BridgeNode::Slot {
  std::mutex mu;
  bool settled = false;
  std::unique_ptr<PendingResult> data;
};

bool BridgeNode::persistOperation(const char* event, const TaskContext& task,
                                  const nlohmann::json& result) {
  auto data = nlohmann::json{{"id", operation_id_}, {"node", fullPath()},
                            {"action", registrationName()}, {"key", ctx_->operationKey()}};
  if (result.is_object()) data["result"] = result;
  auto current = task_.lock();
  if (!current || !task.submission_persisted ||
      !core_->appendJournal(current, event, std::move(data), true)) {
    ctx_->fail("OPERATION_JOURNAL_WRITE_FAILED", "cannot persist " + std::string(event));
    return false;
  }
  return true;
}

BT::NodeStatus BridgeNode::startAction() {
  operation_id_ = action_->operationId(*ctx_);
  if (operation_id_.empty()) return action_->start(*ctx_, makeDone());

  auto task = task_.lock();
  if (!task || task->recovery_id.empty()) {
    ctx_->fail("OPERATION_LINEAGE_REQUIRED", "operation requires a task recovery lineage");
    return BT::NodeStatus::FAILURE;
  }

  const auto found = task->operations.find(operation_id_);
  const bool recovering = found != task->operations.end();
  if (recovering && (found->second.node != fullPath() ||
                     found->second.action != registrationName())) {
    ctx_->fail("OPERATION_ID_CONFLICT", "operation ID belongs to a different action: " + operation_id_);
    return BT::NodeStatus::FAILURE;
  }
  ctx_->operation_key_ = recovering ? found->second.key
      : nlohmann::json::array({task->recovery_id, operation_id_}).dump();
  if (recovering && found->second.committed) {
    if (!persistOperation("operation_committed", *task, found->second.result)) {
      return BT::NodeStatus::FAILURE;
    }
    writeResultToOutputs(*this, action_->providedPorts(), found->second.result);
    core_->appendJournal(task, "operation_restored", {{"id", operation_id_}, {"node", fullPath()}});
    return BT::NodeStatus::SUCCESS;
  }

  if (!persistOperation("operation_intent", *task)) return BT::NodeStatus::FAILURE;
  if (!recovering) {
    task->operations.emplace(operation_id_,
        OperationRecord{fullPath(), registrationName(), ctx_->operationKey(), nullptr, false});
  }
  const auto status = recovering ? action_->recover(*ctx_, makeDone())
                                 : action_->start(*ctx_, makeDone());
  if (status == BT::NodeStatus::SUCCESS) {
    ctx_->fail("OPERATION_RESULT_REQUIRED", "durable action must report success via Done");
    return BT::NodeStatus::FAILURE;
  }
  return status;
}

BT::NodeStatus BridgeNode::onStart() {
  initCtx();
  slot_ = std::make_shared<Slot>();
  // 定时器契约:每次激活至多一个在途节点定时器(当前唯一用户 LlmDecision
  // 的节点级超时)。重复调度会先取消前一个——若未来需要同时多个定时器
  // (心跳+截止),应改为登记集合而不是沿用单 id 覆盖
  ctx_->scheduleTimer_ = [this](auto delay, auto job) {
    if (timer_) {
      if (auto task = task_.lock()) core_->cancelTaskTimer(task->task_id, timer_);
      else core_->scheduler.cancelTimer(timer_);
      timer_ = 0;
    }
    // 任务级登记:触发/取消自动维护 ctx->pending_wakes(兜底 tick 依据)
    if (auto task = task_.lock()) {
      timer_ = core_->scheduleTaskTimer(task->task_id, {delay, std::move(job)});
    } else {
      timer_ = core_->scheduler.schedule({delay, std::move(job)});
    }
    return timer_ != 0;
  };
  failCountAtStart_ =
      (ctx_ && ctx_->failures_) ? ctx_->failures_->size() : 0;
  BT::NodeStatus status = BT::NodeStatus::FAILURE;
  try {
    const auto started = Scheduler::Clock::now();
    status = startAction();
    const auto elapsed = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        Scheduler::Clock::now() - started).count());
    // Only the scheduler updates the high-water mark.
    if (elapsed > core_->max_start_ms.load()) core_->max_start_ms.store(elapsed);
    const auto threshold = core_->slow_start_ms.load();
    if (threshold && elapsed >= threshold) {
      ++core_->slow_starts;
      core_->logf(LogLevel::Warn, "slow action start: " + fullPath() + " (" +
                  std::to_string(elapsed) + " ms)");
    }
  } catch (const std::exception& e) {
    ctx_->fail("ACTION_EXCEPTION", e.what());
    clearPending();
    return BT::NodeStatus::FAILURE;
  }
  if (status != BT::NodeStatus::RUNNING) {
    // 同步完成:以返回值为准,丢弃可能已写入的 pending
    clearPending();
    if (status == BT::NodeStatus::FAILURE) {
      maybeAutoRecordFailure();
    }
  }
  if (status == BT::NodeStatus::RUNNING) {
    // 在途异步激活计数:done 落地或 halt 时在 clearPending 释放
    async_active_ = true;
    if (auto task = task_.lock()) task->pending_async.fetch_add(1);
  }
  if (status == BT::NodeStatus::RUNNING && ctx_->handoff_handler_) {
    if (auto task = task_.lock(); task && task->preemptible) {
      auto handler = std::move(ctx_->handoff_handler_);
      auto weak = std::weak_ptr<Slot>(slot_);
      task->handoff_handlers.emplace(this, [weak, handler = std::move(handler)] {
        const auto slot = weak.lock();
        if (!slot) return;
        {
          std::lock_guard<std::mutex> lock(slot->mu);
          if (slot->settled) return;
        }
        handler();
      });
    }
  }
  return status;
}

BT::NodeStatus BridgeNode::onRunning() {
  // done 已回调:应用结果并返回终态
  if (auto result = takePending()) {
    clearPending();
    if (result->status != BT::NodeStatus::SUCCESS &&
        result->status != BT::NodeStatus::FAILURE) {
      ctx_->fail("INVALID_ACTION_STATUS", "done must report SUCCESS or FAILURE");
      return BT::NodeStatus::FAILURE;
    }
    if (!operation_id_.empty() && result->status == BT::NodeStatus::SUCCESS) {
      auto task = task_.lock();
      if (result->result.is_null()) result->result = nlohmann::json::object();
      if (!task || !result->result.is_object()) {
        ctx_->fail("OPERATION_RESULT_REQUIRED", "durable action result must be an object");
        return BT::NodeStatus::FAILURE;
      }
      if (!persistOperation("operation_committed", *task, result->result)) {
        return BT::NodeStatus::FAILURE;
      }
      auto& operation = task->operations.at(operation_id_);
      operation.result = std::move(result->result);
      operation.committed = true;
    }
    try {
      auto& outputs = result->result;
      if (!operation_id_.empty() && result->status == BT::NodeStatus::SUCCESS) {
        const auto task = task_.lock();
        writeResultToOutputs(*this, action_->providedPorts(),
                             task->operations.at(operation_id_).result);
      } else {
        extractFailKeys(*ctx_, &outputs);
        writeResultToOutputs(*this, action_->providedPorts(), outputs);
      }
    } catch (const std::exception& error) {
      ctx_->fail("PORT_OUTPUT_ERROR", error.what());
      return BT::NodeStatus::FAILURE;
    }
    if (result->status == BT::NodeStatus::FAILURE) {
      // __fail_code 已记录失败:size 变化,此处自动跳过兜底记录
      maybeAutoRecordFailure();
    }
    return result->status;
  }
  // 等待 done 回调唤醒调度器
  return BT::NodeStatus::RUNNING;
}

void BridgeNode::onHalted() {
  clearPending();
  if (ctx_) {
    try {
      action_->halt(*ctx_);
    } catch (...) {
    }
  }
}

std::unique_ptr<BridgeNode::PendingResult> BridgeNode::takePending() {
  std::lock_guard<std::mutex> lk(slot_->mu);
  return std::move(slot_->data);
}

void BridgeNode::clearPending() {
  if (async_active_) {
    async_active_ = false;
    if (auto task = task_.lock()) task->pending_async.fetch_sub(1);
  }
  if (auto task = task_.lock(); task && task->preemptible) {
    task->handoff_handlers.erase(this);
  }
  if (slot_) {
    {
      std::lock_guard<std::mutex> lk(slot_->mu);
      slot_->settled = true;
      slot_->data.reset();
    }
    slot_.reset();
  }
  if (timer_) {
    if (auto task = task_.lock()) core_->cancelTaskTimer(task->task_id, timer_);
    else core_->scheduler.cancelTimer(timer_);
    timer_ = 0;
  }
}

/// 失败自动捕获:动作返回 FAILURE 却没有调用 ctx.fail() 时,
/// 框架兜底记录一条 NODE_FAILURE(失败必须可解释,不依赖作者自觉)
void BridgeNode::maybeAutoRecordFailure() {
  if (!ctx_) {
    return;
  }
  if (ctx_->failures_ && ctx_->failures_->size() != failCountAtStart_) {
    return; // 作者已显式记录
  }
  ctx_->fail("NODE_FAILURE", "action returned FAILURE without ctx.fail()");
}

void BridgeNode::initCtx() {
  std::string taskId = "unknown";
  std::string taskType;
  nlohmann::json inputs = nlohmann::json::object();
  if (auto bb = config().blackboard) {
    const bool idOk = bb->get("@task_id", taskId);
    (void)bb->get("@task_type", taskType);
    if (!idOk && core_) {
      // 无任务身份时无法关联本次动作的失败记录。
      core_->logf(LogLevel::Warn,
                  "BridgeNode '" + name() + "': task_id not readable from "
                  "blackboard (failure recording disabled for this task)");
    }
  }
  // 输入端口快照(激活时刻):{key} 引用解析黑板值,字面量保持 string
  for (const auto& [port, remap] : config().input_ports) {
    if (remap.size() >= 3 && remap.front() == '{' && remap.back() == '}') {
      const std::string key = remap.substr(1, remap.size() - 2);
      if (auto bb = config().blackboard) {
        if (auto entry = bb->getAnyLocked(key)) {
          inputs[port] = nebulabt::anyToJson(entry);
          continue;
        }
      }
      inputs[port] = nullptr;  // 引用的黑板键尚无值
    } else {
      inputs[port] = remap;    // 字面量
    }
  }
  auto task = core_->findTask(taskId);
  task_ = task;
  auto failures = task ? task->failures : nullptr;
  ctx_.reset(new NebulaCtx(*this, std::move(failures),
                           std::move(taskId), std::move(taskType),
                           core_->failure_codes));
  ctx_->inputs_ = std::move(inputs);
}

Done BridgeNode::makeDone() {
  const auto slot = std::weak_ptr<Slot>(slot_);
  const auto core = core_->weak_from_this();
  const auto task = task_;
  return [slot, core, task](BT::NodeStatus status, nlohmann::json result) {
    auto activation = slot.lock();
    if (!activation) return;
    {
      std::lock_guard<std::mutex> lk(activation->mu);
      if (activation->settled) return;
      activation->data = std::make_unique<PendingResult>(
          PendingResult{status, std::move(result)});
      activation->settled = true;
    }
    if (auto engine = core.lock()) engine->requestTick(task.lock());
  };
}

} // namespace detail
} // namespace nebulabt
