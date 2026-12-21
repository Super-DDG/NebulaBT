#pragma once
#include "nebulabt/core/task_group.hpp"

namespace nebulabt::detail {
struct GroupPersistence {
  std::shared_ptr<GroupStore> owner;
  std::unique_ptr<GroupSession> session;
  nlohmann::json identity;
  std::string error;
  void initialize(const TaskGroup& plan, const GroupRecovery& options,
                  std::vector<ChildResult>& results, bool& canceled);
  bool save(const std::vector<ChildResult>& results, bool canceled);
};
} // namespace nebulabt::detail
