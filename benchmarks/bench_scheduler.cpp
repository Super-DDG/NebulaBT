#include <nebulabt/core/engine.hpp>
#include <nebulabt/core/scheduler.hpp>
#include <algorithm>
#include <array>
#include <iostream>
#include <thread>
#include <vector>
using namespace nebulabt;
namespace {
using Clock = std::chrono::steady_clock;
constexpr size_t producers = 4;
void check(bool ok) {
  if (!ok)
    throw std::runtime_error("unexpected rejection or missing work");
}
template <class F> void parallel(F work) {
  std::vector<std::thread> threads;
  for (size_t p = 0; p < producers; ++p)
    threads.emplace_back(work, p);
  for (auto& t : threads)
    t.join();
}
double rate(size_t count, Clock::time_point start) {
  return count / std::chrono::duration<double>(Clock::now() - start).count();
}
nlohmann::json callbacks(size_t batch) {
  constexpr size_t count = 100000;
  size_t done = 0;
  Scheduler s;
  s.start();
  auto start = Clock::now();
  parallel([&](size_t) {
    for (size_t i = 0; i < count / producers; i += batch) {
      if (batch == 1)
        check(s.post([&] { ++done; }));
      else
        check(s.postBatch(
            std::vector<Scheduler::Job>(std::min(batch, count / producers - i), [&] { ++done; })));
    }
  });
  s.drainAndStop();
  check(done == count);
  return {{"jobs", done}, {"batch", batch}, {"jobs_per_sec", rate(count, start)}};
}
nlohmann::json tasks(size_t count) {
  Engine engine;
  engine.setLogger([](LogLevel, const std::string&) {});
  EngineLimits limits;
  limits.max_retained_blackboards = 0;
  engine.setLimits(limits);
  engine.prepareTemplate(
      "work",
      R"(<root BTCPP_format="4"><BehaviorTree ID="T"><AlwaysSuccess/></BehaviorTree></root>)");
  std::vector<double> submit(count);
  auto start = Clock::now();
  parallel([&](size_t p) {
    // Bound retained handles and outstanding work per producer.
    std::array<TaskHandle, 64> window;
    for (size_t i = 0; i < count / producers; ++i) {
      auto& slot = window[i % window.size()];
      if (slot)
        check(slot.wait() == TaskState::Succeeded);
      TaskSpec spec;
      spec.timeout_ms = 60000;
      auto before = Clock::now();
      auto next = engine.submitTemplate("work", std::move(spec));
      submit[i * producers + p] =
          std::chrono::duration<double, std::micro>(Clock::now() - before).count();
      check(static_cast<bool>(next));
      slot = std::move(next);
    }
    for (auto& slot : window)
      if (slot)
        check(slot.wait() == TaskState::Succeeded);
  });
  auto tps = rate(count, start);
  auto stats = engine.schedulerStats();
  check(!stats.rejected_jobs && !stats.fired_timers);
  std::sort(submit.begin(), submit.end());
  auto q = [&](size_t p) { return submit.at(count * p / 100 - 1); };
  return {{"tasks", count},
          {"tasks_per_sec", tps},
          {"submit_us", {{"p50", q(50)}, {"p95", q(95)}, {"p99", q(99)}}},
          {"peak_pending_jobs", stats.peak_pending_jobs},
          {"max_queue_delay_ms", stats.max_queue_delay_ms}};
}
} // namespace
int main() {
  for (size_t batch : {1, 32})
    std::cout << callbacks(batch).dump() << std::endl;
  for (size_t n : {1000, 10000, 100000})
    std::cout << tasks(n).dump() << std::endl;
}
