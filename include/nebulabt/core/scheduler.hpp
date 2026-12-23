#pragma once
/// 事件驱动调度器:框架中唯一的 tick 驱动源。
///
/// - post(job):将 job 投递到调度线程执行(任意线程可调,线程安全)
/// - callLater(delay, job):定时事件
/// 没有可执行事件时，调度线程等待通知或下一项定时器。
///
/// 虚拟时钟模式(M6):setVirtualClock 后,定时器不再由真实时间触发,
/// 而是随 advanceVirtualTime(ms) 推进虚拟时间、把到期定时器物化为调度
/// 作业(仍由调度线程串行执行)。测试中重试/超时/看门狗零真实等待。

#include "nebulabt/core/clock.hpp"
#include "nebulabt/core/frame.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <map>
#include <unordered_map>
#include <thread>
#include <vector>

namespace nebulabt {

namespace detail { struct EngineCore; }

class Scheduler {
public:
  using Clock = std::chrono::steady_clock;
  using Job = std::function<void()>;
  using TimerId = uint64_t;

  struct TimerSpec {
    std::chrono::milliseconds delay;
    Job job;
    bool repeat = false;
  };

  ~Scheduler();

  void start();
  void stop();
  bool running() const { return running_.load(); }

  /// 启用虚拟时钟模式(须在 start() 之前调用;clock 不可为空)。
  /// 启用后 callLater 的定时器只在 advanceVirtualTime 推进时触发。
  void setVirtualClock(std::shared_ptr<VirtualClock> clock);

  /// 资源上限，0 表示不限。队列上限只用于普通作业。
  void setLimits(size_t max_jobs, size_t max_timers);

  /// 线程安全;job 在调度线程串行执行。返回 false = 被拒绝(超限/已停止)
  bool post(Job job);

  /// Admit the whole batch in FIFO order or reject it without enqueueing any job.
  /// Timers may run between jobs. Empty batches succeed without reserving space.
  bool postBatch(std::vector<Job> batch);

  /// 线程安全;delay 毫秒后在调度线程执行 job。返回 false = 被拒绝
  bool callLater(std::chrono::milliseconds delay, Job job);
  TimerId schedule(TimerSpec timer);
  void cancelTimer(TimerId id);
  uint64_t nowMs();

  /// Admit an initial job and reserve all of its timers together.
  /// On rejection, neither the job nor any of its timers is scheduled.
  bool postTask(Job job, std::vector<TimerSpec> timers,
                std::vector<TimerId>& timerIds);

  /// 排空后停止:不再接受新任务,等队列清空且在飞 job 完成后 join。
  /// 未触发的定时器被丢弃(销毁路径上的策略定时器已无意义)。
  /// 用于 Engine 析构:保证已投递的收尾作业(如取消任务)真正执行。
  void drainAndStop();

  /// 外部循环驱动模式(M9,单次开关):停掉自带线程,改由宿主在
  /// 自己的事件循环里周期性调用 poll() 推进。用于 Qt 集成——调度作业
  /// 与定时器回调改在宿主线程(QTimer 驱动 poll 的线程)串行执行,
  /// 业务回调控 dispatch 回宿主线程免去 QMetaObject 封送。
  /// 建议在任何 submit 之前调用。无返回线程模式的能力(单向开关)。
  void setManualMode(bool enable = true);

  /// 手动模式下处理一轮待决工作(非阻塞):执行全部排队作业与到期
  /// 定时器,repeat 定时器重新排期。返回执行的作业数。
  /// 仅调用线程安全:宿主必须固定在同一线程轮询(与 Qt 主线程一致)。
  /// 非手动模式调用是 no-op 返回 0。
  size_t poll();
  /// Advance virtual time first, then dispatch a bounded batch on the host thread.
  /// Requires a virtual clock and external loop. Invalid mode or reentry throws.
  FrameStats advanceFrame(uint64_t delta_ms, FrameBudget budget = {});

  /// 仅虚拟时钟模式:推进虚拟时间并把到期定时器按(到期时间,注册序)
  /// 物化为调度作业。真实时钟模式返回 false。
  /// 手动模式下,物化的到期作业在调用线程内就地执行完才返回(两相推进
  /// 语义不变);非手动模式仍由调度线程执行。
  bool advanceVirtualTime(uint64_t ms);

private:
  friend struct detail::EngineCore;
  friend class Engine;
  friend class StudioRecorder;
  uint64_t max_queue_delay_ms_ = 0;
  uint64_t max_timer_lateness_ms_ = 0;
  Clock::time_point job_start_{};

  struct QueuedJob {
    Job job;
    bool counted;
    Clock::time_point enqueued = Clock::now();
  };
  using TimerQueue = std::map<std::pair<uint64_t, TimerId>, TimerSpec>;

  bool postInternal(Job job);
  bool enqueue(Job job, bool counted);
  bool takeReady(Job& job, bool& lastWasTimer, uint64_t now);
  bool admitLocked(size_t jobs, size_t timers);
  bool needsWakeLocked() const { return !manual_ && !in_flight_ && jobs_.empty(); }
  uint64_t rejected_jobs_ = 0;
  uint64_t dispatched_jobs_ = 0;
  uint64_t fired_timers_ = 0;
  size_t peak_pending_jobs_ = 0;
  TimerId insertTimer(TimerSpec timer);
  uint64_t nowLocked() const;
  bool idleLocked() const;
  void loop();
  void runGuarded(const Job& job);
  /// 执行就绪作业与到期定时器直到无就绪项(持锁进入,返回时仍持锁)。
  /// loop() 与手动模式(poll/advanceVirtualTime/drainAndStop)共用
  size_t runReady(std::unique_lock<std::mutex>& lk, const FrameBudget* budget = nullptr,
                  Clock::time_point start = {});
  bool manual_last_timer_ = false;

  std::shared_ptr<VirtualClock> vclock_;  // 非空 = 虚拟时钟模式
  bool manual_ = false;                   // 外部循环驱动(M9):无自带线程
  // 手动模式唯一执行者线程(首个 poll/advance 绑定;其他线程拒绝执行,
  // 防止析构排空与宿主 poll 并发跑作业破坏串行 tick 模型)。mu_ 保护
  std::thread::id manual_exec_tid_{};
  std::atomic<bool> exec_refused_warned_{false};  // 拒绝告警只发一次
  std::thread thread_;
  std::mutex mu_;
  std::condition_variable cv_;
  std::deque<QueuedJob> jobs_;
  TimerQueue timers_;
  std::unordered_map<TimerId, TimerQueue::iterator> timer_index_;
  TimerId timer_seq_ = 0;
  std::thread::id loop_tid_{};
  size_t pending_jobs_ = 0;
  size_t max_jobs_ = 0;
  size_t max_timers_ = 0;
  bool stopped_ = true;
  bool draining_ = false;
  bool in_flight_ = false;
  std::atomic<bool> running_{false};
};

} // namespace nebulabt
