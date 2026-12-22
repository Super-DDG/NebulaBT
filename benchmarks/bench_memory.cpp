// Linux process snapshots. Launch once per case to isolate allocator history.
#include <nebulabt/core/engine.hpp>
#include <nebulabt/version.hpp>
#include <charconv>
#include <cstdio>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <sys/resource.h>
#ifdef __GLIBC__
#include <malloc.h>
#if __GLIBC_PREREQ(2, 33)
#define NEBULA_MALLINFO2
#endif
#endif

using namespace nebulabt;
namespace {
struct Hold final : NebulaAction {
  BT::PortsList providedPorts() const override { return {}; }
  BT::NodeStatus start(NebulaCtx&, const Done&) override { return BT::NodeStatus::RUNNING; }
};
struct Sample {
  long rss_kib = 0;
  long peak_kib = 0;
  uint64_t heap = 0;
};
Sample sample() {
  Sample s;
#ifdef NEBULA_MALLINFO2
  auto m = mallinfo2();
  s.heap = m.uordblks + m.hblkhd;
#endif
  auto file = std::fopen("/proc/self/smaps_rollup", "r");
  if (!file)
    throw std::runtime_error("Linux /proc/self/smaps_rollup required");
  char line[256];
  while (std::fgets(line, sizeof(line), file))
    if (std::sscanf(line, "Rss: %ld", &s.rss_kib) == 1)
      break;
  std::fclose(file);
  rusage usage{};
  if (!s.rss_kib || getrusage(RUSAGE_SELF, &usage) != 0)
    throw std::runtime_error("process snapshot failed");
  s.peak_kib = usage.ru_maxrss;
  return s;
}
void to_json(nlohmann::json& j, const Sample& s) {
  j = {{"rss_kib", s.rss_kib}, {"peak_rss_kib", s.peak_kib}, {"heap_bytes", nullptr}};
#ifdef NEBULA_MALLINFO2
  j["heap_bytes"] = s.heap;
#endif
}
void check(bool ok, const char* message) {
  if (!ok)
    throw std::runtime_error(message);
}
} // namespace
int main(int argc, char** argv) try {
  check(argc == 3,
        "usage: nebulabt_memory_bench <1..10000> <base|blackboard|trace|timer|retention>");
  unsigned count = 0;
  std::string_view value = argv[1], mode = argv[2];
  auto r = std::from_chars(value.data(), value.data() + value.size(), count);
  check(r.ec == std::errc{} && r.ptr == value.data() + value.size() && count && count <= 10000,
        "invalid count");
  bool retain = mode == "retention";
  check(mode == "base" || mode == "blackboard" || mode == "timer" || mode == "trace" || retain,
        "invalid mode");
  check(!retain || count <= 64, "retention probe limited to 64 tasks");
  constexpr auto xml =
      R"(<root BTCPP_format="4"><BehaviorTree ID="T"><Hold/></BehaviorTree></root>)";
  (void)sample();
  auto process = sample();
  Sample idle, active, terminal, released, trimmed;
  size_t journal = 0;
  {
    Engine engine(std::make_shared<VirtualClock>());
    engine.setExternalLoop();
    engine.setLogger([](LogLevel, const std::string&) {});
    engine.registerAction("Hold", std::make_shared<Hold>());
    EngineLimits limits;
    limits.max_retained_blackboards = retain ? count : 0;
    engine.setLimits(limits);
    engine.poll();
    idle = sample();
    {
      std::vector<TaskHandle> handles;
      handles.reserve(count);
      for (unsigned i = 0; i < count; ++i) {
        TaskSpec spec;
        if (mode == "blackboard" || retain)
          spec.params["payload"] = std::string(retain ? 65536 : 4096, 'x');
        if (mode == "timer")
          spec.timeout_ms = 60000;
        spec.trace_nodes = mode == "trace";
        auto task = engine.submitFromText(xml, spec);
        check(static_cast<bool>(task), "submission failed");
        handles.push_back(std::move(task));
      }
      engine.poll();
      for (auto& t : handles)
        check(t.state() == TaskState::Running, "task did not start");
      active = sample();
      journal = handles.front().journal().size();
      for (auto& t : handles)
        check(t.cancel(), "cancel rejected");
      engine.poll();
      for (auto& t : handles)
        check(t.state() == TaskState::Canceled, "task did not cancel");
      check(engine.activeTasks().empty(), "tasks remain active");
      terminal = sample();
    }
    released = sample();
    limits.max_retained_blackboards = 0;
    engine.setLimits(limits);
    trimmed = sample();
  }
  auto destroyed = sample();
  nlohmann::json output = {{"version", kVersion},
                           {"profile", NEBULA_MEMORY_PROFILE},
                           {"tasks", count},
                           {"mode", mode},
                           {"first_task_active_events", journal},
                           {"process", process},
                           {"idle", idle},
                           {"active", active},
                           {"terminal", terminal},
                           {"released", released},
                           {"trimmed", trimmed},
                           {"destroyed", destroyed}};
  std::cout << output.dump() << '\n';
  return 0;
} catch (const std::exception& e) {
  std::cerr << e.what() << '\n';
  return 1;
}
