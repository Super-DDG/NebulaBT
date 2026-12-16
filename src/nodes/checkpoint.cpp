#include "nebulabt/nodes/checkpoint.hpp"

#include "nebulabt/core/any_json.hpp"

#include <behaviortree_cpp/blackboard.h>
#include <set>
#include <vector>

namespace nebulabt {

CheckpointNode::CheckpointNode(const std::string& name,
                               const BT::NodeConfig& config,
                               ICheckpointHost* host)
  : BT::DecoratorNode(name, config), host_(host) {}

BT::PortsList CheckpointNode::providedPorts() {
  return {
    BT::InputPort<std::string>("id", "检查点标识;同树内唯一,恢复时按它匹配"),
  };
}

std::string CheckpointNode::taskIdFromBlackboard() const {
  std::string taskId;
  if (auto bb = config().blackboard) {
    (void)bb->get("@task_id", taskId);
  }
  return taskId;
}

// 快照:枚举黑板全部键(排除框架键),按 Any::type() 精确分发。
// 注意:不能用 bb->get<T>(key, out) 逐类型试探——BT.CPP 对类型不匹配的
// 键会抛 Any::convert 异常,而不是返回 false。
CheckpointSnapshot CheckpointNode::captureSnapshot() const {
  auto bb = config().blackboard;
  CheckpointSnapshot snapshot;
  if (!bb) {
    return snapshot;
  }
  static const std::set<std::string> kFrameworkKeys = {"task_id", "task_type"};
  for (const auto keyView : bb->getKeys()) {
    const std::string key(keyView);
    if (kFrameworkKeys.count(key)) {
      continue;
    }
    auto entry = bb->getAnyLocked(key);
    if (!entry) {
      continue;
    }
    const nlohmann::json v = nebulabt::anyToJson(entry);
    if (entry->type() == typeid(nlohmann::json)) {
      snapshot.types[key] = "json";
      snapshot.values[key] = v;
    } else if (!v.is_null()) {
      if (entry->type() == typeid(int)) snapshot.types[key] = "int";
      snapshot.values[key] = v;
    }
    // 其它类型 v0 跳过(见头文件已知限制)
  }
  return snapshot;
}

void CheckpointNode::restoreSnapshot(const CheckpointSnapshot& snapshot) {
  auto bb = config().blackboard;
  if (!bb || !snapshot.values.is_object()) return;
  for (auto it = snapshot.values.begin(); it != snapshot.values.end(); ++it) {
    const auto& key = it.key();
    if (key == "task_id" || key == "task_type" || (!key.empty() && key.front() == '@')) {
      continue;
    }
    const auto& v = it.value();
    const auto type = snapshot.types.value(key, "");
    const auto entry = bb->getEntry(key);
    if (type == "json" || (entry && entry->info.type() == typeid(nlohmann::json)) ||
        v.is_object()) {
      bb->set(key, v);
    } else if (v.is_string()) {
      bb->set(key, v.get<std::string>());
    } else if (v.is_number_integer()) {
      if (type == "int") {
        bb->set(key, v.get<int>());
      } else {
        bb->set(key, v.get<int64_t>());
      }
    } else if (v.is_number_float()) {
      bb->set(it.key(), v.get<double>());
    } else if (v.is_boolean()) {
      bb->set(it.key(), v.get<bool>());
    } else if (v.is_array()) {
      std::vector<std::string> vec;
      for (const auto& e : v) {
        vec.push_back(e.is_string() ? e.get<std::string>() : e.dump());
      }
      bb->set(it.key(), vec);
    }
  }
}

BT::NodeStatus CheckpointNode::tick() {
  // 快照已记录(SUCCESS):非 halt 类重 tick(自定义父层)透传缓存态,
  // 子节点(副作用)不重跑。Reactive 父层对已完成节点 halt 复位后重跑
  // 属 BT reactive 语义,由加载期警告提示;WhileLoop 迭代经 halt 重置
  if (status() == BT::NodeStatus::SUCCESS) {
    return BT::NodeStatus::SUCCESS;
  }
  if (status() == BT::NodeStatus::IDLE) {
    cp_id_ = getInput<std::string>("id").value_or("");
    if (cp_id_.empty()) {
      throw BT::RuntimeError("Checkpoint: 'id' port is required");
    }
    task_id_ = taskIdFromBlackboard();
    // 恢复:该检查点上一轮已完成 -> 跳过子节点,恢复黑板
    CheckpointSnapshot snapshot;
    if (host_ && host_->restoreCheckpoint(task_id_, cp_id_, snapshot)) {
      restoreSnapshot(snapshot);
      host_->checkpointRestored(task_id_, cp_id_, snapshot);
      resetChild();
      return BT::NodeStatus::SUCCESS;
    }
  }

  const BT::NodeStatus childStatus = child()->executeTick();
  if (childStatus == BT::NodeStatus::SUCCESS) {
    if (host_) host_->recordCheckpoint(task_id_, cp_id_, captureSnapshot());
    resetChild();
  }
  return childStatus;
}

} // namespace nebulabt
