#pragma once
/// 任务模型:TaskSpec(提交) / TaskHandle(查询、取消、explain)。

#include "nebulabt/core/failure.hpp"
#include "nebulabt/core/resources.hpp"
#include "nebulabt/core/journal.hpp"
#include <behaviortree_cpp/contrib/json.hpp>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace nebulabt {

namespace detail {
struct TaskContext;
struct EngineCore;
}

/// 注意拼写:这里用过去式 Succeeded/Failed/Canceled,
/// 而 BT::NodeStatus 是 SUCCESS/FAILURE(现在式)——写断言时别混用
enum class TaskState { Queued, Running, Succeeded, Failed, Canceled, Pausing, Paused, Stopping, Compensating };

/// A published lifecycle edge. Time is relative to submission on the engine clock.
struct TaskTransition {
  std::string task_id;
  TaskState from;
  TaskState to;
  uint64_t elapsed_ms;
  std::string reason;
};

/// Admission policy when a requested resource is in use or has a queued claimant.
enum class ResourcePolicy { Reject, Queue, Preempt };
const char* toString(TaskState s);
inline bool isTerminal(TaskState s) {
  return s == TaskState::Succeeded || s == TaskState::Failed || s == TaskState::Canceled;
}

/// 任务提交描述
struct TaskSpec {
  std::string task_id;    // 留空则自动生成
  std::string task_type;  // 注入黑板 task_type
  /// params 注入黑板规则(1.5.0 由 `slots` 改名:Qt 的 `#define slots`
  /// 宏会吞掉该标识符,集成 Qt 的工程无法编译——新名字避开了保留字冲突):
  ///   schema 声明为 int/double/bool 且类型匹配 -> 按真实类型注入
  ///   string -> 黑板 string
  ///   array  -> 黑板 vector<string>(ForEach 直接可用)
  ///   其它   -> dump() 为 string
  nlohmann::json params = nlohmann::json::object();
  /// 任务 params schema(可选;格式见 core/schema.hpp,JSON 键名仍为
  /// "slots" 以保持树包清单向后兼容)。
  /// 提供后启用加载期严格校验:L1 提交↔schema + L2 树↔schema 数据流检查;
  /// 不提供 = 关闭校验,完全向后兼容。
  nlohmann::json schema = nlohmann::json::object();
  /// 任务级超时(毫秒,0 = 不限制)。超时触发:halt 整棵树 +
  /// 记录 TASK_TIMEOUT 失败 + 终态 FAILED(策略引擎 M1 的第一块)
  uint64_t timeout_ms = 0;
  /// 任务 watchdog(毫秒,M4):RUNNING 期间静默(无节点状态迁移)超过
  /// 该值触发 Engine::setWatchdog 的回调;> 0 时覆盖引擎默认值,
  /// 是否 halt 由引擎的 halt_on_trigger 决定。0 = 跟随引擎默认
  uint64_t watchdog_ms = 0;
  /// 断点恢复(M2,可选):上一轮任务的事件日志(TaskHandle::journal()
  /// 或 journal sink 落盘后的数组)。提交同一棵树时,已完成的 Checkpoint
  /// 跳过子节点并恢复黑板——上一轮已提交的副作用不重复执行。
  nlohmann::json resume_journal = nlohmann::json::array();
  /// 树包版本显式钉住(M3,可选):非空时路由到指定 pack 版本,
  /// 忽略灰度策略(恢复重跑必须与原版本一致,恢复路径内部使用)
  std::string pack_version;
  /// 资源仲裁(M5,可选):任务声明占用的互斥资源(如 "gripper","bin_3")。
  /// 一次获取全部资源，直到任务终态或到达经确认的交接点。
  std::vector<std::string> resources;
  /// Groot2 实时可视化端口(M7,可选;0 = 关闭):该任务运行期间向
  /// Groot2 GUI 实时推送节点状态(BT.CPP 自带 publisher)。
  /// 每个运行中任务需独立端口;端口被占用时告警并继续(不影响执行)
  uint16_t groot2_port = 0;

  ResourcePolicy resource_policy = ResourcePolicy::Reject;
  int priority = 0;  // Higher values run first. Equal priorities use submission order.
  /// Opt into cooperative pause, preemption and stop via tree YieldPoint nodes.
  bool preemptible = false;

  /// Maximum wait per asynchronous compensation step. Zero keeps legacy behavior.
  uint64_t compensation_timeout_ms = 0;
  /// Include node transitions and consumed signal values in the journal.
  bool trace_nodes = false;
  /// Optional pack identity when several packs provide the same task type.
  std::string pack_name;
  /// 黑板继承(M9,可选):提交时并入指定历史任务终态的黑板快照
  /// (同键由 params 覆盖)。快照在本进程内保留(容量
  /// EngineLimits::max_retained_blackboards,默认 64,0 = 关闭);
  /// 服务 task-per-cycle 常驻业务——跨轮记忆不再手工搬运 params。
  /// 注意:spec.schema 存在时,继承键同样受 L1 校验(需在 schema 声明)
  std::string inherit_blackboard_from;

  /// Typed requests supplement legacy exclusive names. A phase replaces the full set.
  std::vector<ResourceRequest> requests;
  std::map<std::string, std::vector<ResourceRequest>> resource_phases;
  std::string dedup_key;
  uint64_t deadline_ms = 0;  // Relative scheduling hint, independent of timeout_ms.
  uint64_t delay_ms = 0;     // Initial queue delay. Requires Queue or Preempt.

};

/// 任务句柄
class TaskHandle {
public:
  TaskHandle() = default;

  /// 被拒绝的提交:空句柄 + 拒绝原因(Engine 内部构造)
  explicit TaskHandle(std::string submitError) : error_(std::move(submitError)) {}

  explicit operator bool() const { return static_cast<bool>(ctx_); }
  bool empty() const { return !ctx_; }

  /// 提交被拒时的原因(资源冲突/上限/校验失败/解析失败等);
  /// 成功提交返回空串。配合 operator bool 使用:
  ///   auto task = engine.submitTask(spec);
  ///   if (!task) { log(task.error()); }
  std::string error() const { return error_; }

  std::string taskId() const;
  TaskState state() const;

  /// 阻塞等待终态并返回(测试/示例用;服务侧请用 Engine::onFinished 回调)
  TaskState wait();

  /// 带超时等待;超时返回当前状态(通常仍为 RUNNING)
  TaskState waitFor(std::chrono::milliseconds timeout) const;

  /// 请求取消。true 表示请求已接收，最终状态通过 wait()/state() 查询。
  bool cancel();

  /// Ask a preemptible task to pause at its next YieldPoint.
  bool pause();
  /// Return a manually paused task to the resource queue.
  bool resume();

  /// 结构化失败快照
  std::vector<FailureRecord> failures() const;

  /// 任务事件日志快照(可整体作为新任务的 resume_journal)
  std::vector<JournalEvent> journal() const;

  /// Read lifecycle, timings and direct blockers without posting a tree job.
  /// Returns JSON null for an empty handle. Terminal timings are frozen.
  nlohmann::json snapshot() const;

  /// 执行报告:树形结构 + 各节点状态 + 失败记录。
  /// include_blackboard = true 时附带 "blackboard" 对象(键 -> 当前值,
  /// 排除 @ 框架键;不支持的黑板类型导出 null)——排查 params 注入、
  /// 端口类型锁问题时按键列出黑板,避免大黑板全量 dump 的顾虑由调用方
  /// 自己控制。任务 RUNNING 中调用同样安全(随树快照在调度线程内采集)
  nlohmann::json explain(bool include_blackboard = false) const;

private:
  friend class Engine;
  friend class EnginePool;
  friend class StudioRecorder;
  friend struct detail::EngineCore;
  TaskHandle(std::shared_ptr<detail::TaskContext> ctx,
             std::shared_ptr<detail::EngineCore> core);

  std::shared_ptr<detail::TaskContext> ctx_;
  std::shared_ptr<detail::EngineCore> core_;
  std::string error_;  // 仅被拒提交:拒绝原因
};

} // namespace nebulabt
