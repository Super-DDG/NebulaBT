// Fixed work, eight producers and bounded in-flight handles. Report speedup
// relative to the same workload on one engine, without assuming a CPU quota.
#include <nebulabt/core/engine_pool.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>
using namespace nebulabt;
namespace {
using Clock = std::chrono::steady_clock;
constexpr size_t producers = 8;
constexpr size_t count = 8192;
struct Compute final : NebulaAction {
  BT::PortsList providedPorts() const override { return {}; }
  BT::NodeStatus start(NebulaCtx&, const Done&) override {
    // One independent fixed-step integration per task.
    double position = 1, velocity = 0;
    for (int i = 0; i < 5000; ++i) {
      velocity -= 0.001 * position;
      position += 0.001 * velocity;
    }
    return position > 0.28 && position < 0.29 ? BT::NodeStatus::SUCCESS : BT::NodeStatus::FAILURE;
  }
};
double measure(size_t workers, bool compute, double baseline) {
  EnginePool pool(workers, [compute](Engine& e, size_t) {
    e.setLogger([](LogLevel, const std::string&) {});
    EngineLimits limits;
    limits.max_retained_blackboards = 0;
    e.setLimits(limits);
    e.registerAction("Compute", std::make_shared<Compute>());
    e.prepareTemplate(
        "work",
        compute
            ? R"(<root BTCPP_format="4"><BehaviorTree ID="T"><Compute/></BehaviorTree></root>)"
            : R"(<root BTCPP_format="4"><BehaviorTree ID="T"><AlwaysSuccess/></BehaviorTree></root>)");
  });
  std::vector<std::thread> threads;
  std::vector<double> latency(count);
  std::vector<std::vector<size_t>> routed(producers, std::vector<size_t>(workers));
  const auto start = Clock::now();
  for (size_t p = 0; p < producers; ++p)
    threads.emplace_back([&, p] {
      std::array<TaskHandle, 32> window;
      auto complete = [](TaskHandle& task) {
        if (task && task.wait() != TaskState::Succeeded)
          throw std::runtime_error("task failed");
      };
      for (size_t i = 0; i < count / producers; ++i) {
        auto& previous = window[i % window.size()];
        complete(previous);
        auto begin = Clock::now();
        auto result = pool.submitTemplate("work");
        latency[p * (count / producers) + i] =
            std::chrono::duration<double, std::micro>(Clock::now() - begin).count();
        if (!result.task)
          throw std::runtime_error(result.task.error());
        ++routed[p][result.worker];
        previous = std::move(result.task);
      }
      for (auto& task : window)
        complete(task);
    });
  for (auto& t : threads)
    t.join();
  const double rate = count / std::chrono::duration<double>(Clock::now() - start).count();
  std::sort(latency.begin(), latency.end());
  std::vector<size_t> distribution(workers);
  for (const auto& row : routed)
    for (size_t i = 0; i < workers; ++i)
      distribution[i] += row[i];
  std::cout << nlohmann::json{{"workload", compute ? "integration" : "empty"},
                              {"workers", workers},
                              {"tasks", count},
                              {"per_worker", distribution},
                              {"tasks_per_sec", rate},
                              {"speedup", baseline ? rate / baseline : 1.0},
                              {"submit_p99_us", latency[(count * 99 + 99) / 100 - 1]}}
                   .dump()
            << std::endl;
  return rate;
}
} // namespace
int main() {
  for (bool compute : {false, true}) {
    auto baseline = measure(1, compute, 0);
    for (size_t n : {2, 4, 8})
      measure(n, compute, baseline);
  }
}
