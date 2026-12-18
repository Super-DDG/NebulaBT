#include "nebulabt/core/scheduler.hpp"

#include <algorithm>
#include <cstdio>
#include <limits>

namespace nebulabt {

namespace {
uint64_t deadlineAfter(uint64_t now, std::chrono::milliseconds delay) {
  const auto ms = static_cast<uint64_t>(std::max<int64_t>(0, delay.count()));
  return now + std::min(ms, std::numeric_limits<uint64_t>::max() - now);
}
} // namespace

Scheduler::~Scheduler() {
  stop();
}

void Scheduler::setVirtualClock(std::shared_ptr<VirtualClock> clock) {
  std::lock_guard<std::mutex> lk(mu_);
  vclock_ = std::move(clock);
}

void Scheduler::start() {
  std::lock_guard<std::mutex> lk(mu_);
  if (!stopped_) return;
  stopped_ = false;
  draining_ = false;
  thread_ = std::thread(&Scheduler::loop, this);
  running_.store(true);
}

void Scheduler::stop() {
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (stopped_) return;
    stopped_ = true;
  }
  cv_.notify_all();
  if (thread_.joinable()) thread_.join();

  std::deque<QueuedJob> abandonedJobs;
  TimerQueue abandonedTimers;
  {
    std::lock_guard<std::mutex> lk(mu_);
    abandonedJobs.swap(jobs_);
    abandonedTimers.swap(timers_);
    timer_index_.clear();
    pending_jobs_ = 0;
  }
  running_.store(false);
}

void Scheduler::setLimits(size_t max_jobs, size_t max_timers) {
  std::lock_guard<std::mutex> lk(mu_);
  max_jobs_ = max_jobs;
  max_timers_ = max_timers;
}

bool Scheduler::post(Job job) {
  return enqueue(std::move(job), true);
}

bool Scheduler::postInternal(Job job) {
  return enqueue(std::move(job), false);
}

bool Scheduler::enqueue(Job job, bool counted) {
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (stopped_ || draining_ ||
        (counted && max_jobs_ && pending_jobs_ >= max_jobs_)) {
      return false;
    }
    jobs_.push_back({std::move(job), counted});
    if (counted) ++pending_jobs_;
  }
  cv_.notify_all();
  return true;
}

uint64_t Scheduler::nowLocked() const {
  if (vclock_) return vclock_->nowMs();
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
      Clock::now().time_since_epoch()).count());
}

uint64_t Scheduler::nowMs() {
  std::lock_guard<std::mutex> lk(mu_);
  return nowLocked();
}

Scheduler::TimerId Scheduler::insertTimer(TimerSpec timer) {
  if (timer.repeat && timer.delay.count() <= 0) {
    timer.delay = std::chrono::milliseconds(1);
  }
  const auto id = ++timer_seq_;
  const auto deadline = deadlineAfter(nowLocked(), timer.delay);
  auto it = timers_.emplace(std::make_pair(deadline, id), std::move(timer)).first;
  timer_index_.emplace(id, it);
  return id;
}

bool Scheduler::postTask(Job job, std::vector<TimerSpec> timers,
                         std::vector<TimerId>& timerIds) {
  timerIds.reserve(timers.size());
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (stopped_ || draining_ ||
        (max_jobs_ && pending_jobs_ >= max_jobs_) ||
        (max_timers_ && !timers.empty() &&
         (timers_.size() >= max_timers_ || timers.size() > max_timers_ - timers_.size()))) {
      return false;
    }
    for (auto& timer : timers) timerIds.push_back(insertTimer(std::move(timer)));
    jobs_.push_back({std::move(job), true});
    ++pending_jobs_;
  }
  cv_.notify_all();
  return true;
}

bool Scheduler::callLater(std::chrono::milliseconds delay, Job job) {
  return schedule({delay, std::move(job)}) != 0;
}

Scheduler::TimerId Scheduler::schedule(TimerSpec timer) {
  TimerId id;
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (stopped_ || draining_ || (max_timers_ && timers_.size() >= max_timers_)) {
      return 0;
    }
    id = insertTimer(std::move(timer));
  }
  cv_.notify_all();
  return id;
}

void Scheduler::cancelTimer(TimerId id) {
  TimerQueue::node_type canceled;
  {
    std::lock_guard<std::mutex> lk(mu_);
    const auto it = timer_index_.find(id);
    if (it == timer_index_.end()) return;
    canceled = timers_.extract(it->second);
    timer_index_.erase(it);
  }
  cv_.notify_all();
}

bool Scheduler::idleLocked() const {
  return jobs_.empty() && !in_flight_ &&
         (timers_.empty() || timers_.begin()->first.first > nowLocked());
}

bool Scheduler::advanceVirtualTime(uint64_t ms) {
  std::unique_lock<std::mutex> lk(mu_);
  if (!vclock_ || std::this_thread::get_id() == loop_tid_) return false;
  const auto ready = [&] { return stopped_ || draining_ || idleLocked(); };
  cv_.wait(lk, ready);
  if (stopped_ || draining_) return false;
  vclock_->advance(ms);
  cv_.notify_all();
  if (manual_) {
    // 无自带线程:物化的到期作业在调用线程内就地执行完(两相推进
    // 语义不变——advance 返回后引擎状态确定)
    runReady(lk);
    return !stopped_ && !draining_;
  }
  cv_.wait(lk, ready);
  return !stopped_ && !draining_;
}

void Scheduler::drainAndStop() {
  TimerQueue abandonedTimers;
  {
    std::unique_lock<std::mutex> lk(mu_);
    if (stopped_) return;
    draining_ = true;
    abandonedTimers.swap(timers_);
    timer_index_.clear();
    cv_.notify_all();
    if (manual_) {
      // 无自带线程:剩余收尾作业在调用线程就地执行
      runReady(lk);
    } else {
      cv_.wait(lk, [&] { return jobs_.empty() && !in_flight_; });
    }
    stopped_ = true;
  }
  cv_.notify_all();
  if (thread_.joinable()) thread_.join();
  running_.store(false);
}

void Scheduler::setManualMode(bool enable) {
  std::thread worker;
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (enable == manual_) return;
    manual_ = enable;
    if (enable && !stopped_) {
      // 停掉自带线程,队列与定时器原样保留,改由 poll() 驱动
      stopped_ = true;
      cv_.notify_all();
      worker = std::move(thread_);
    }
  }
  // 必须先 join(stopped_ 保持 true)再恢复 stopped_=false——持锁翻转会让
  // 工作线程错过停止标志,join 永久阻塞。窗口内 post 被拒:文档要求在
  // submit 之前切换
  if (worker.joinable()) worker.join();
  {
    std::lock_guard<std::mutex> lk(mu_);
    stopped_ = false;
    draining_ = false;
    running_.store(true);
  }
}

size_t Scheduler::poll() {
  std::unique_lock<std::mutex> lk(mu_);
  if (!manual_ || stopped_ || draining_) return 0;
  const size_t executed = runReady(lk);
  cv_.notify_all();
  return executed;
}

size_t Scheduler::runReady(std::unique_lock<std::mutex>& lk) {
  size_t executed = 0;
  bool lastWasTimer = false;
  while (true) {
    Job job;
    const auto now = nowLocked();
    auto timer = timers_.begin();
    if (timer != timers_.end() && timer->first.first <= now &&
        (!lastWasTimer || jobs_.empty())) {
      lastWasTimer = true;
      const auto id = timer->first.second;
      if (timer->second.repeat) {
        job = timer->second.job;
        auto entry = timers_.extract(timer);
        entry.key().first = deadlineAfter(now, entry.mapped().delay);
        timer_index_.at(id) = timers_.insert(std::move(entry)).position;
      } else {
        job = std::move(timer->second.job);
        timer_index_.erase(id);
        timers_.erase(timer);
      }
    } else if (!jobs_.empty()) {
      lastWasTimer = false;
      job = std::move(jobs_.front().job);
      if (jobs_.front().counted) --pending_jobs_;
      jobs_.pop_front();
    } else {
      break;
    }

    in_flight_ = true;
    lk.unlock();
    runGuarded(job);
    job = nullptr;
    lk.lock();
    in_flight_ = false;
    ++executed;
  }
  return executed;
}

void Scheduler::loop() {
  std::unique_lock<std::mutex> lk(mu_);
  loop_tid_ = std::this_thread::get_id();
  bool lastWasTimer = false;
  while (!stopped_) {
    Job job;
    const auto now = nowLocked();
    auto timer = timers_.begin();
    if (timer != timers_.end() && timer->first.first <= now &&
        (!lastWasTimer || jobs_.empty())) {
      lastWasTimer = true;
      const auto id = timer->first.second;
      if (timer->second.repeat) {
        job = timer->second.job;
        auto entry = timers_.extract(timer);
        entry.key().first = deadlineAfter(now, entry.mapped().delay);
        timer_index_.at(id) = timers_.insert(std::move(entry)).position;
      } else {
        job = std::move(timer->second.job);
        timer_index_.erase(id);
        timers_.erase(timer);
      }
    } else if (!jobs_.empty()) {
      lastWasTimer = false;
      job = std::move(jobs_.front().job);
      if (jobs_.front().counted) --pending_jobs_;
      jobs_.pop_front();
    } else {
      if (vclock_ || timer == timers_.end()) {
        cv_.wait(lk);
      } else {
        const auto next = timer->first.first;
        const auto wait_ms = std::min<uint64_t>(next - now, 86400000);
        cv_.wait_for(lk, std::chrono::milliseconds(wait_ms));
      }
      continue;
    }

    in_flight_ = true;
    lk.unlock();
    runGuarded(job);
    job = nullptr;
    lk.lock();
    in_flight_ = false;
    cv_.notify_all();
  }
  loop_tid_ = {};
}

void Scheduler::runGuarded(const Job& job) {
  try {
    if (job) job();
  } catch (const std::exception& e) {
    std::fprintf(stderr, "[nebulabt] Scheduler job exception: %s\n", e.what());
  } catch (...) {
    std::fprintf(stderr, "[nebulabt] Scheduler job unknown exception\n");
  }
}

} // namespace nebulabt
