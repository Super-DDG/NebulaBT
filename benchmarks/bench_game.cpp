// 1,000 persistent NPC trees. Timer callbacks and wake jobs share the same budget.
#include <nebulabt/adapters/game.hpp>
#include <algorithm>
#include <array>
#include <iostream>

using namespace nebulabt;
using namespace std::chrono_literals;

namespace {
struct Think final : NebulaAction {
  size_t updates = 0;
  BT::PortsList providedPorts() const override { return {}; }
  BT::NodeStatus start(NebulaCtx&, const Done&) override {
    ++updates;
    return BT::NodeStatus::SUCCESS;
  }
};
} // namespace

int main() {
  constexpr size_t population = 1000;
  constexpr size_t cycles = 8;
  constexpr FrameBudget budget{128, 2000us};
  std::array<int, 3> intervals{16, 64, 256};
  auto think = std::make_shared<Think>();
  game::GameLoop loop;
  loop.engine().setLogger([](LogLevel, const std::string&) {});
  loop.engine().registerAction("Think", think);
  std::vector<TaskHandle> tasks;
  for (size_t i = 0; i < population; ++i) {
    auto xml = R"(<root BTCPP_format="4"><BehaviorTree ID="NPC"><Repeat num_cycles=")" +
               std::to_string(cycles) + R"("><Sequence><Game_Wait ms=")" +
               std::to_string(intervals[i % intervals.size()]) +
               R"("/><Think/></Sequence></Repeat></BehaviorTree></root>)";
    auto task = loop.engine().submitFromText(xml);
    if (!task)
      return 1;
    tasks.push_back(task);
  }
  std::vector<int64_t> times;
  size_t peak = 0, backlog = 0, overruns = 0;
  for (size_t i = 0; i < 10000; ++i) {
    auto frame = loop.tick(16ms, budget);
    times.push_back(frame.elapsed.count());
    peak = std::max(peak, frame.jobs);
    backlog += frame.ready_remaining;
    overruns += frame.elapsed > budget.wall_time;
    if (think->updates == population * cycles && !frame.ready_remaining)
      break;
  }
  for (auto& task : tasks)
    if (task.state() != TaskState::Succeeded)
      return 2;
  std::sort(times.begin(), times.end());
  std::cout << "npc=" << population << " updates=" << think->updates << " frames=" << times.size()
            << " peak_jobs=" << peak << " backlog_frames=" << backlog << " overruns=" << overruns
            << " p50_us=" << times[times.size() / 2]
            << " p95_us=" << times[(times.size() * 95 - 1) / 100] << " max_us=" << times.back()
            << "\n";
  return peak <= budget.max_jobs && think->updates == population * cycles ? 0 : 3;
}
