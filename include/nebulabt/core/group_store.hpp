#pragma once
#include <behaviortree_cpp/contrib/json.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace nebulabt {
/// Exclusive session for a single workflow. Throw on any I/O or durability failure.
/// Implementations must not re-enter the engine or group from these methods.
class GroupSession {
public:
  virtual ~GroupSession() = default;
  /// nullopt means absent. Never treat unreadable data as an absent workflow.
  virtual std::optional<nlohmann::json> load() = 0;
  /// Atomically replace the last durable snapshot before returning.
  virtual void save(const nlohmann::json& snapshot) = 0;
};

class GroupStore {
public:
  virtual ~GroupStore() = default;
  virtual std::unique_ptr<GroupSession> open() = 0;
};

/// POSIX local filesystem, one path per logical workflow.
std::shared_ptr<GroupStore> fileGroupStore(std::string path);

enum class RecoveryMode { Create, Resume };
enum class Resolution { Unknown, Succeeded, Failed, Retry };
struct UncertainChild {
  std::string group_id;
  std::string name;
  std::string task_id;
  uint64_t attempt;
};

struct GroupRecovery {
  std::shared_ptr<GroupStore> store;
  std::string group_id;
  RecoveryMode mode = RecoveryMode::Create;
  /// Query authoritative state on the submitter thread. Retry only when safe.
  std::function<Resolution(const UncertainChild&)> reconcile;
};
} // namespace nebulabt
