// Paired samples on the same engine. Time the first action independently
// of submit returning, since the scheduler can start executing before then.
#include <nebulabt/core/engine.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <vector>
using namespace nebulabt;
namespace {
using Clock = std::chrono::steady_clock;
using Samples = std::vector<int64_t>;
int64_t nowNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch())
      .count();
}
struct Probe final : NebulaAction {
  std::atomic<int64_t> started{0};
  BT::PortsList providedPorts() const override { return {}; }
  BT::NodeStatus start(NebulaCtx&, const Done&) override {
    started.store(nowNs());
    return BT::NodeStatus::SUCCESS;
  }
};
nlohmann::json percentiles(Samples v) {
  std::sort(v.begin(), v.end());
  auto us = [&](size_t p) { return v.at((v.size() * p + 99) / 100 - 1) / 1000.0; };
  return {{"p50", us(50)}, {"p95", us(95)}, {"p99", us(99)}};
}
struct Result {
  Samples submit, first, finish;
  nlohmann::json report() const {
    return {{"count", submit.size()},
            {"submit_us", percentiles(submit)},
            {"first_action_us", percentiles(first)},
            {"completed_us", percentiles(finish)}};
  }
};
} // namespace
int main() {
  const std::string xml =
      R"(<root BTCPP_format="4"><BehaviorTree ID="Main"><Sequence><Probe/><AlwaysSuccess/><AlwaysSuccess/></Sequence></BehaviorTree></root>)";
  Engine engine;
  engine.setLogger([](LogLevel, const std::string&) {});
  auto probe = std::make_shared<Probe>();
  engine.registerAction("Probe", probe);
  EngineLimits limits;
  limits.max_retained_blackboards = 0;
  engine.setLimits(limits);
  auto before = nowNs();
  engine.prepareTemplate("task", xml);
  auto prepare = nowNs() - before;
  Result plain, cached;
  for (int i = -100; i < 5000; ++i) {
    for (int j = 0; j < 2; ++j) {
      bool prepared = (i + j) % 2 == 0;
      auto& result = prepared ? cached : plain;
      probe->started.store(0);
      auto start = nowNs();
      auto task = prepared ? engine.submitTemplate("task") : engine.submitFromText(xml);
      auto submitted = nowNs();
      if (!task || task.wait() != TaskState::Succeeded)
        throw std::runtime_error("task failed");
      auto done = nowNs();
      auto first = probe->started.load();
      if (first < start || first > done)
        throw std::runtime_error("invalid first action timestamp");
      if (i >= 0) {
        result.submit.push_back(submitted - start);
        result.first.push_back(first - start);
        result.finish.push_back(done - start);
      }
    }
  }
  auto raw = plain.report(), hot = cached.report();
  std::cout
      << nlohmann::json{{"prepare_us", prepare / 1000.0}, {"xml", raw}, {"prepared", hot}}.dump()
      << std::endl;
  // Use the same run's baseline to avoid a machine-specific time budget.
  return hot["submit_us"]["p50"].get<double>() < raw["submit_us"]["p50"].get<double>() ? 0 : 1;
}
