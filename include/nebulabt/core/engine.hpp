#pragma once
/// NebulaBT 引擎:任务生命周期 + 事件驱动调度 + 结构化失败。
/// 分层与子系统职责见 docs/DESIGN.md。
///
/// 用法:
///   Engine engine;
///   engine.registerAction("MyNode", std::make_shared<MyAction>());
///   auto task = engine.submitFromText(xml, spec);
///   task.wait();
///   task.explain();

#include "nebulabt/core/clock.hpp"
#include "nebulabt/core/frame.hpp"
#include "nebulabt/core/events.hpp"
#include "nebulabt/core/executor.hpp"
#include "nebulabt/core/pack.hpp"
#include "nebulabt/core/task.hpp"
#include "nebulabt/core/task_group.hpp"
#include "nebulabt/sdk/action.hpp"
#include "nebulabt/sdk/adapter.hpp"
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace BT {
class Tree; // 前向声明(全局 ::BT),仅用于 Engine 私有成员的 shared_ptr
}

namespace nebulabt {

struct StudioOptions;

enum class LogLevel { Info, Warn, Error };

/// 引擎资源上限(M4):0 = 不限。嵌入式/长期运行服务建议显式设置,
/// 防止失控的任务/回调无界增长吃掉内存
struct EngineLimits {
  /// 已接收的最大任务数，含排队和暂停。超过上限会拒绝提交。
  size_t max_active_tasks = 0;
  /// 普通调度作业上限。已接收任务的完成通知和取消请求有单独保证。
  size_t max_pending_jobs = 0;
  /// 定时器上限。任务级策略在提交时预留，容量不足则拒绝提交。
  size_t max_pending_timers = 0;
  /// 单任务内存 journal 事件上限(0 = 不限)。触顶:新事件不再入内存
  /// (sink 落盘不受影响),并告警一次——上限太小会丢检查点事件,
  /// 恢复时已完成段被重执行,按任务事件量调大
  size_t max_journal_events = 1000;
  /// 兜底 tick 周期(毫秒,0 = 关闭,默认 50)。树返回 RUNNING 而引擎
  /// 已无任何待决事件(无在途异步完成、无节点定时器)时,按此周期兜底
  /// tick 一次,并告警一次——"resetChild + return RUNNING"式树内同步
  /// 循环(KeepRunningUntilFailure/Repeat 包纯同步子树)在此机制下仍能
  /// 前进。周期越大越省 CPU、循环节奏越粗;关闭后此类树将停摆(仅推荐
  /// 明确不接受树内循环的部署关闭)
  uint64_t fallback_tick_ms = 50;
  /// 跨任务黑板继承(M9):终态任务的黑板快照保留条数(0 = 关闭)。
  /// 降低上限立即按完成顺序淘汰最旧快照;TaskSpec::inherit_blackboard_from 消费
  size_t max_retained_blackboards = 64;
  /// Maximum number of retained signal keys (0 = unlimited).
  size_t max_signal_keys = 256;
  size_t max_events = 1024;
  EventOverflow event_overflow = EventOverflow::DropOldest;
  size_t max_state_keys = 256;
};

class Engine {
public:
  /// 任务终态回调(在调度线程执行,应当快速返回)
  using StateCallback = std::function<void(const TaskTransition&)>;
  using FinishedCallback = std::function<void(TaskHandle)>;
  using LogCallback = std::function<void(LogLevel, const std::string&)>;
  /// journal 事件回调，统一在调度线程串行执行。
  using JournalSink = std::function<void(const JournalEvent&)>;
  /// Return true after the event reaches the storage durability required by the application.
  using DurableJournalSink = std::function<bool(const JournalEvent&)>;
  /// watchdog 触发回调(调度线程执行):task_id + 无节点迁移的静默毫秒数
  using WatchdogCallback =
      std::function<void(const std::string& task_id, uint64_t quiet_ms)>;

  /// vclock 非空 = 虚拟时钟模式(M6):超时/重试延时/watchdog 均随
  /// advanceTime() 推进而触发,测试零真实等待。默认真实时钟。
  explicit Engine(std::shared_ptr<VirtualClock> vclock = {});
  ~Engine();
  /// Start read-only local monitoring and return the private browser URL.
  /// Call from the host thread. Port 0 selects a free port. Throws on startup failure.
  std::string enableStudio(uint16_t port = 8765);
  /// Configure a new session. Disable the existing server before changing options.
  std::string enableStudio(uint16_t port, const StudioOptions& options);
  void disableStudio() noexcept;
  Engine(const Engine&) = delete;
  Engine& operator=(const Engine&) = delete;

  /// Register an XML node tag and its runtime port declarations before loading trees.
  void registerAction(const std::string& registrationId, NebulaActionPtr action);
  /// Register a complete instance before loading trees. Tags are <instance>_<local name>.
  /// Empty instance defaults to plugin.id. Failure leaves the node registry unchanged.
  AdapterInfo installAdapter(const AdapterPlugin& plugin, std::string instance = {});
  /// Ordered by instance name.
  std::vector<AdapterInfo> adapters() const;

  /// Run blocking work off the scheduler. A positive deadline includes queue time.
  void registerBlockingAction(const std::string& name, std::shared_ptr<Executor> executor,
                              BlockingWork work, BT::PortsList ports = {},
                              std::chrono::milliseconds deadline = {});
  /// Process-local wall-clock health metrics, including the current scheduler job.
  SchedulerStats schedulerStats() const;
  /// Configure synchronous action-start warnings. Zero disables warnings.
  void setSlowActionThreshold(std::chrono::milliseconds threshold);

  /// Submit XML text. Check the returned handle before waiting for completion.
  TaskHandle submitFromText(const std::string& xmlText, TaskSpec spec = {});
  /// Parse XML and its includes once per engine. Throws on error, preserving any
  /// previous definition. Each submission gets independent nodes and blackboards.
  void prepareTemplate(const std::string& name, const std::string& xmlText);
  TaskHandle submitTemplate(const std::string& name, TaskSpec spec = {});
  /// Removing a definition does not affect instances already created.
  bool removeTemplate(const std::string& name);
  TaskGroupHandle submitGroup(TaskGroup group);
  TaskGroupHandle submitGroup(TaskGroup group, GroupRecovery recovery);
  /// Submit a tree from an XML file.
  TaskHandle submitFromFile(const std::string& xmlPath, TaskSpec spec = {});

  /// Parse and validate every tree in a pack directory. Register actions first.
  /// The directory must contain pack.json or, with YAML support, pack.yaml.
  /// Throws on invalid manifests, unresolved nodes or schema errors.
  void loadPack(const std::string& manifestDir);

  /// 已加载 pack 提供的任务类型清单(编排宿主展示/路由用)
  struct TaskTypeInfo {
    std::string task_type;
    std::string pack;
    std::string version;
  };
  std::vector<TaskTypeInfo> loadedTaskTypes() const;

  /// Resolve a task type from a loaded pack and apply its schema and timeout defaults.
  /// On rejection the returned handle is empty and error() describes the cause.
  TaskHandle submitTask(TaskSpec spec);

  /// 灰度路由:task_id 哈希 % 100 < percent 的任务路由到指定版本,
  /// 其余走该 pack 的最高版本;TaskSpec.pack_version 显式钉住优先
  void setCanary(const std::string& packName, const std::string& version,
                 int percent);

  /// 加载期校验(不提交任务):解析树 + 按 schema 做 L2 树↔schema
  /// 数据流检查。返回错误列表(空 = 通过)。`nebula validate` CLI 的后端。
  std::vector<std::string> validate(const std::string& xmlText,
                                    const nlohmann::json& schema = {});

  /// Configure while idle. Invalid capacities or active tasks leave the policy unchanged.
  bool configureScheduling(SchedulingOptions options);
  /// Block new leases until the host explicitly clears the quarantine.
  bool setResourceQuarantine(const std::string& name, bool isolated);
  nlohmann::json resourceSnapshot() const;
  /// Schedule a short recurring submission callback. Returns a cancellation function.
  /// An empty function indicates rejection. Already executing callbacks may finish.
  std::function<void()> every(std::chrono::milliseconds period, std::function<void()> submit);

  /// Copy active handles in task ID order. Each handle remains valid after completion.
  std::vector<TaskHandle> activeTasks() const;
  /// Snapshot without copying or sorting handles.
  size_t activeTaskCount() const;

  /// Replace the lifecycle observer. Runs on the scheduler outside engine locks.
  /// Keep callbacks short and never wait for another task. Pass {} to unsubscribe.
  void onStateChanged(StateCallback cb);

  void onFinished(FinishedCallback cb);

  /// Observe journal events. Observers cannot acknowledge durable writes.
  void setJournalSink(JournalSink cb);
  /// Return true from the sink only after the event meets the storage durability contract.
  void setDurableJournalSink(DurableJournalSink cb);

  /// Thread-safe latest-value store. Updates may coalesce and old values remain visible.
  /// Use a per-operation identifier when correlating a device response.
  bool publishSignal(const std::string& name, nlohmann::json value);
  /// Engine-local broadcast log. Empty filter fields match all records.
  EventCursor subscribe(std::string topic = {}, std::optional<EventKind> kind = {},
                        std::string correlation_id = {}) const;
  EventRead readEvent(EventCursor& cursor) const;
  bool publishEvent(std::string topic, nlohmann::json payload = nullptr,
                    std::string correlation_id = {});
  std::optional<std::string> sendCommand(std::string topic, nlohmann::json payload = nullptr);
  bool acknowledge(const std::string& command_id, nlohmann::json payload = nullptr);
  /// Explicit retention watermark, for example after all readers have advanced.
  void discardEventsThrough(uint64_t sequence);
  nlohmann::json eventStats() const;
  bool setState(std::string key, nlohmann::json value, uint64_t ttl_ms = 0);
  std::optional<StateValue> getState(const std::string& key, uint64_t max_age_ms = 0) const;

  /// Select a loaded version for new submissions and clear that pack's canary.
  /// Returns false if the requested version is unavailable.
  bool activatePackVersion(const std::string& pack, const std::string& version);

  /// Verify the exact pack/version and task type referenced by a recovery journal.
  /// Returns an empty string when the installed pack matches.
  std::string checkRecoveryPack(const nlohmann::json& journal) const;

  /// 日志回调(默认输出到 stderr)
  void setLogger(LogCallback cb);

  /// 资源上限(M4)。可在任意时刻调用;建议引擎创建后立即设置
  void setLimits(const EngineLimits& limits);

  /// 仅虚拟时钟模式:推进虚拟时间 ms,到期定时器(超时/重试延时/
  /// watchdog 巡检)随即在调度线程触发。真实时钟模式无效并告警。
  void advanceTime(uint64_t ms);

  /// 外部循环驱动(M9,Qt 集成等):停掉调度器自带线程,改由宿主在
  /// 自己的事件循环里周期调用 poll() 推进——全部调度作业与定时器回调
  /// 改在宿主线程串行执行,业务回调控派发回宿主线程,免去每个异步动作
  /// 手写 QMetaObject::invokeMethod 封送。建议在任何 submit 之前调用。
  /// 单向开关:enable=false 显式拒绝(销毁引擎重建)。手动模式绑定首个
  /// 执行线程:poll/advanceTime/析构都应在同一线程(宿主主线程)进行,
  /// 其他线程的 poll 被拒绝并告警
  void setExternalLoop(bool enable = true);

  /// 处理一轮待决作业与到期定时器(非阻塞;仅 setExternalLoop 后有效,
  /// 返回执行的作业数)。宿主须固定在同一线程轮询——Qt 即主线程:
  ///   QTimer* timer = new QTimer(window);
  ///   QObject::connect(timer, &QTimer::timeout, [&engine] { engine.poll(); });
  ///   timer->start(10);   // 10ms 粒度足够(兜底 tick 默认 50ms)
  size_t poll();
  /// Advance virtual time first, then dispatch a bounded batch on the host thread.
  /// Requires a virtual clock and external loop. Invalid mode or reentry throws.
  FrameStats advanceFrame(uint64_t delta_ms, FrameBudget budget = {});

  /// 失败码登记表(M8):失败码是接口——先声明后使用。
  /// 声明后,ctx.fail() 使用未登记的码会在 FailureRecord 标记
  /// undeclared_code(explain 可筛出拼写错误);登记表为空 = 不校验。
  /// pack 清单的 task.failure_codes 在 loadPack 时自动声明。
  void declareFailureCodes(const std::map<std::string, std::string>& codes);

  /// 任务 watchdog(M4):任务 RUNNING 期间超过 interval 毫秒无任何节点
  /// 状态迁移 → 触发回调并告警;halt_on_trigger 时同时 halt 整棵树、
  /// 记录 TASK_WATCHDOG 失败并终态 FAILED。
  /// interval = 0 关闭(默认)。TaskSpec.watchdog_ms > 0 可按任务覆盖。
  /// 嵌入式防"任务悄悄卡死":崩溃可恢复,卡死必须可发现。
  void setWatchdog(std::chrono::milliseconds interval, bool halt_on_trigger,
                   WatchdogCallback cb = {});

private:
  friend class EnginePool;
  TaskHandle submitXml(const std::string& source, TaskSpec spec, bool prepared,
                       detail::EngineCore* history = nullptr);
  friend struct detail::GroupRun;
  friend class StudioRecorder;
  TaskGroupHandle submitGroupImpl(TaskGroup group, const GroupRecovery* recovery);
  static TaskHandle submitTree(const std::shared_ptr<detail::EngineCore>& core_,
                        std::shared_ptr<BT::Tree> tree, TaskSpec spec,
                        const std::string& packName = {},
                        const std::string& packVersion = {}, bool fromFile = false,
                        std::function<void(TaskState)> joined = {},
                        detail::EngineCore* history = nullptr);
  TaskHandle submitFromFile(const std::string& xmlPath, TaskSpec spec,
                            const std::string& packName,
                            const std::string& packVersion);
  /// 提交校验:返回错误列表(空 = 通过);错误同时经引擎日志上报
  std::vector<std::string> validateTask(BT::Tree& tree,
                                        const TaskSpec& spec) const;

  std::shared_ptr<detail::EngineCore> core_;
  struct StudioServer;
  std::shared_ptr<StudioServer> studio_;
};

} // namespace nebulabt
