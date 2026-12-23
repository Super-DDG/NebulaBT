#include <nebulabt/core/engine_pool.hpp>
#include <cstdlib>
#include <iostream>
#include <future>
#include <set>
#include <thread>
#include <vector>
using namespace nebulabt;
using namespace std::chrono_literals;
#define CHECK(x)                                                                                   \
  do {                                                                                             \
    if (!(x)) {                                                                                    \
      std::cerr << __LINE__ << " " << #x << std::endl;                                             \
      std::abort();                                                                                \
    }                                                                                              \
  } while (false)
namespace {
constexpr auto ok =
    R"(<root BTCPP_format="4"><BehaviorTree ID="T"><AlwaysSuccess/></BehaviorTree></root>)";
struct Gate final : NebulaAction {
  std::promise<std::thread::id> entered;
  std::promise<void> release;
  BT::PortsList providedPorts() const override { return {}; }
  BT::NodeStatus start(NebulaCtx&, const Done&) override {
    entered.set_value(std::this_thread::get_id());
    release.get_future().wait();
    return BT::NodeStatus::SUCCESS;
  }
};
void parallelism() {
  std::vector<std::shared_ptr<Gate>> gates;
  EnginePool pool(2, [&](Engine& engine, size_t worker) {
    CHECK(worker == gates.size());
    gates.push_back(std::make_shared<Gate>());
    engine.registerAction("Gate", gates.back());
    engine.prepareTemplate(
        "blocked", R"(<root BTCPP_format="4"><BehaviorTree ID="T"><Gate/></BehaviorTree></root>)");
    engine.prepareTemplate("ok", ok);
  });
  auto first = pool.submitTemplate("blocked", {}, 0);
  CHECK(first.task && first.worker == 0);
  auto thread0 = gates[0]->entered.get_future().get();
  auto second = pool.submitTemplate("blocked");
  CHECK(second.task && second.worker == 1);
  auto thread1 = gates[1]->entered.get_future().get();
  CHECK(thread0 != thread1);
  auto pending = pool.submitTemplate("ok", {}, 0);
  CHECK(pending.task && pending.worker == 0);
  CHECK(pool.activeTaskCount(0) == 2);
  CHECK(pool.schedulerStats(0).pending_jobs == 1);
  gates[1]->release.set_value();
  CHECK(second.task.wait() == TaskState::Succeeded);
  CHECK(!isTerminal(pending.task.state()));
  gates[0]->release.set_value();
  CHECK(first.task.wait() == TaskState::Succeeded);
  CHECK(pending.task.wait() == TaskState::Succeeded);
}
struct Hold final : NebulaAction {
  BT::PortsList providedPorts() const override { return {}; }
  BT::NodeStatus start(NebulaCtx&, const Done&) override { return BT::NodeStatus::RUNNING; }
};
void routing() {
  TaskHandle retained;
  {
    EnginePool pool(3, [](Engine& e, size_t) {
      e.registerAction("Hold", std::make_shared<Hold>());
      e.prepareTemplate(
          "hold", R"(<root BTCPP_format="4"><BehaviorTree ID="T"><Hold/></BehaviorTree></root>)");
      e.prepareTemplate("ok", ok);
    });
    CHECK(pool.size() == 3);
    TaskSpec spec;
    spec.resources = {"arm", "base"};
    auto owner = pool.submitTemplate("hold", spec);
    CHECK(owner.task && owner.worker == 0);
    spec.resources = {"arm"};
    CHECK(!pool.submitTemplate("hold", spec).task);
    CHECK(!pool.submitTemplate("hold", spec, 1).task);
    spec.resources.clear();
    spec.dedup_key = "x";
    CHECK(!pool.submitTemplate("hold", spec, 2).task);
    CHECK(owner.task.cancel());
    CHECK(owner.task.wait() == TaskState::Canceled);
    TaskSpec named;
    named.task_id = "parent";
    named.params["slot"] = "test";
    auto parent = pool.submitTemplate("ok", named);
    CHECK(parent.worker == 0 && parent.task && parent.task.wait() == TaskState::Succeeded);
    TaskSpec next;
    next.inherit_blackboard_from = "parent";
    auto child = pool.submitTemplate("ok", next);
    CHECK(child.worker == 0 && child.task && child.task.wait() == TaskState::Succeeded);
    CHECK(child.task.explain(true)["blackboard"]["slot"] == "test");
    bool threw = false;
    try {
      pool.submitTemplate("ok", {}, 3);
    } catch (const std::out_of_range&) {
      threw = true;
    }
    CHECK(threw);
    CHECK(!pool.submitTemplate("missing").task);
    retained = pool.submitTemplate("hold", {}, 1).task;
    CHECK(retained);
  }
  CHECK(isTerminal(retained.state()));
}
void limits() {
  EnginePool pool(2, [](Engine& e, size_t) {
    e.setLogger([](LogLevel, const std::string&) {});
    EngineLimits limits;
    limits.max_active_tasks = 1;
    e.setLimits(limits);
    e.registerAction("Hold", std::make_shared<Hold>());
    e.prepareTemplate(
        "hold", R"(<root BTCPP_format="4"><BehaviorTree ID="T"><Hold/></BehaviorTree></root>)");
  });
  auto a = pool.submitTemplate("hold");
  CHECK(a.task && a.worker == 0);
  CHECK(!pool.submitTemplate("hold", {}, 0).task);
  auto b = pool.submitTemplate("hold");
  CHECK(b.task && b.worker == 1);
  CHECK(!pool.submitTemplate("hold").task);
}
void configure(Engine& engine, size_t) {
  engine.setLogger([](LogLevel, const std::string&) {});
  engine.registerAction("Hold", std::make_shared<Hold>());
  engine.prepareTemplate(
      "hold", R"(<root BTCPP_format="4"><BehaviorTree ID="T"><Hold/></BehaviorTree></root>)");
  engine.prepareTemplate("ok", ok);
}
void globalAdmission() {
  EnginePool pool(4, configure, {3, {}});
  std::vector<std::thread> producers;
  std::atomic<int> accepted{0};
  for (size_t i = 0; i < 8; ++i)
    producers.emplace_back([&, i] {
      TaskSpec spec;
      spec.task_id = "duplicate";
      if (pool.submitTemplate("hold", spec, i % 4).task)
        ++accepted;
    });
  for (auto& t : producers)
    t.join();
  CHECK(accepted == 1 && pool.stats().rejected == 7);
  auto found = pool.findTask("duplicate");
  CHECK(found && found->task.taskId() == "duplicate");
  CHECK(!pool.findTask("missing"));
  CHECK(pool.submitTemplate("hold", {}, 0).task);
  CHECK(pool.submitTemplate("hold", {}, 1).task);
  CHECK(!pool.submitTemplate("hold", {}, 2).task);
  CHECK(pool.activeTasks().size() == 3 && pool.stats().peak == 3);
  CHECK(!pool.waitIdle(0ms));
  CHECK(found->task.cancel());
  CHECK(found->task.wait() == TaskState::Canceled);
  CHECK(!pool.findTask("duplicate"));
  TaskSpec again;
  again.task_id = "duplicate";
  CHECK(pool.submitTemplate("hold", again, 2).task);
  pool.close();
  CHECK(pool.stats().closed);
  CHECK(pool.cancelAll() == 3);
  CHECK(pool.waitIdle(5s));
  CHECK(!pool.submitTemplate("ok").task);
  CHECK(pool.stats().active == 0 && pool.stats().rejected == 9);
}
void ownership() {
  EnginePool pool(2, configure, {0, {{"camera", 1}}});
  TaskSpec spec;
  spec.resources = {"camera"};
  auto camera = pool.submitTemplate("hold", spec);
  CHECK(camera.task && camera.worker == 1);
  CHECK(!pool.submitTemplate("hold", spec, 0).task);
  CHECK(!pool.submitTemplate("hold", spec).task);
  spec.resources = {"arm"};
  spec.resource_phases["capture"] = {{"camera"}};
  CHECK(!pool.submitTemplate("ok", spec).task);
  spec.resource_phases.clear();
  auto arm = pool.submitTemplate("hold", spec);
  CHECK(arm.task && arm.worker == 0);
  CHECK(pool.cancelAll() == 2 && pool.waitIdle(5s));
  TaskSpec parent;
  parent.params["station"] = "a";
  parent.params["step"] = "one";
  auto a = pool.submitTemplate("ok", parent, 1);
  CHECK(a.task.wait() == TaskState::Succeeded);
  TaskSpec child;
  child.inherit_blackboard_from = a.task.taskId();
  child.params["step"] = "two";
  CHECK(!pool.submitTemplate("ok", child, 0).task);
  auto b = pool.submitTemplate("ok", child, 0, a.worker);
  CHECK(b.task && b.task.wait() == TaskState::Succeeded);
  auto board = b.task.explain(true)["blackboard"];
  CHECK(board["station"] == "a" && board["step"] == "two");
}
void buses() {
  EnginePool pool(2, [](Engine& e, size_t) {
    configure(e, 0);
    e.prepareTemplate(
        "broadcast",
        R"(<root BTCPP_format="4"><BehaviorTree ID="T"><Sequence><CheckState key="ready" equals="true"/><WaitForEvent topic="start" after="0"/><WaitForSignal key="go"/></Sequence></BehaviorTree></root>)");
  });
  const std::vector<bool> all{true, true};
  CHECK(pool.broadcastState("ready", true) == all);
  CHECK(pool.broadcastEvent("start") == all);
  auto a = pool.submitTemplate("broadcast", {}, 0);
  auto b = pool.submitTemplate("broadcast", {}, 1);
  CHECK(a.task && b.task);
  pool.close();
  CHECK(pool.broadcastSignal("go", true) == all);
  CHECK(pool.waitIdle(5s));
  CHECK(a.task.state() == TaskState::Succeeded && b.task.state() == TaskState::Succeeded);
#ifdef TEST_POOL_STUDIO
  auto first = pool.enableStudio(0);
  auto second = pool.enableStudio(1);
  CHECK(!first.empty() && !second.empty() && first != second);
  pool.disableStudio(1);
  pool.disableStudio(0);
#endif
}
void pauseResume() {
  EnginePool pool(2, [](Engine& e, size_t) {
    e.prepareTemplate(
        "cooperate",
        R"(<root BTCPP_format="4"><BehaviorTree ID="T"><Sequence><WaitForSignal key="handoff"/><YieldPoint/><AlwaysSuccess/></Sequence></BehaviorTree></root>)");
  });
  TaskSpec spec;
  spec.preemptible = true;
  auto a = pool.submitTemplate("cooperate", spec, 0);
  auto b = pool.submitTemplate("cooperate", spec, 1);
  CHECK(a.task && b.task);
  auto both = [&](TaskState expected) {
    auto until = std::chrono::steady_clock::now() + 5s;
    while (a.task.state() != expected || b.task.state() != expected) {
      CHECK(std::chrono::steady_clock::now() < until);
      std::this_thread::sleep_for(1ms);
    }
  };
  both(TaskState::Running);
  CHECK(pool.pauseAll() == 2);
  both(TaskState::Pausing);
  pool.broadcastSignal("handoff", true);
  both(TaskState::Paused);
  CHECK(pool.resumeAll() == 2);
  CHECK(pool.waitIdle(5s));
  both(TaskState::Succeeded);
}

void concurrent() {
  EnginePool pool(4, [](Engine& e, size_t) {
    e.setLogger([](LogLevel, const std::string&) {});
    e.prepareTemplate("ok", ok);
  });
  std::vector<std::thread> threads;
  for (int p = 0; p < 4; ++p)
    threads.emplace_back([&] {
      for (int i = 0; i < 100; ++i) {
        auto result = pool.submitTemplate("ok");
        CHECK(result.worker < 4 && result.task && result.task.wait() == TaskState::Succeeded);
      }
    });
  for (auto& t : threads)
    t.join();
  for (size_t i = 0; i < pool.size(); ++i)
    CHECK(pool.schedulerStats(i).dispatched_jobs > 0);
}
// Race eight submitters against snapshots, drain waiters and a closing host.
// Keep active IDs stable until cancellation so every admission is observable.
void admissionRace(size_t limit) {
  EnginePool pool(4, configure, {limit, {}});
  std::atomic<size_t> accepted{0};
  std::atomic<bool> stop{false};
  std::thread reader([&] {
    while (!stop.load()) {
      const auto stats = pool.stats();
      CHECK(!limit || (stats.active <= limit && stats.peak <= limit));
      auto snapshot = pool.activeTasks();
      std::set<std::string> ids;
      for (auto& item : snapshot) {
        CHECK(item.task);
        CHECK(ids.insert(item.task.taskId()).second);
      }
      std::this_thread::yield();
    }
  });
  std::vector<std::thread> producers;
  for (size_t p = 0; p < 8; ++p)
    producers.emplace_back([&, p] {
      for (size_t i = 0; i < 32; ++i) {
        TaskSpec spec;
        spec.task_id = "race-" + std::to_string(p * 32 + i);
        const auto result = pool.submitTemplate("hold", spec, p % 4);
        if (result.task) {
          auto found = pool.findTask(spec.task_id);
          CHECK(found && found->worker == p % 4);
          ++accepted;
        }
      }
    });
  for (auto& producer : producers)
    producer.join();
  const size_t expected = limit ? limit : 256;
  CHECK(accepted == expected);
  CHECK(pool.stats().active == expected && pool.stats().peak == expected);
  CHECK(pool.stats().rejected == 256 - expected);
  std::thread waiter([&] { CHECK(pool.waitIdle(10s)); });
  pool.close();
  CHECK(!pool.submitTemplate("ok").task);
  CHECK(pool.cancelAll() == expected);
  CHECK(pool.waitIdle(10s));
  waiter.join();
  stop = true;
  reader.join();
  CHECK(pool.activeTasks().empty() && pool.stats().active == 0);
}

void closeRace() {
  EnginePool pool(4, configure);
  std::atomic<int> started{0};
  std::vector<std::thread> producers;
  for (int i = 0; i < 8; ++i)
    producers.emplace_back([&] {
      auto first = pool.submitTemplate("ok");
      CHECK(first.task);
      ++started;
      for (int j = 0; j < 64; ++j) {
        bool closed = pool.stats().closed;
        auto r = pool.submitTemplate("ok");
        if (closed)
          CHECK(!r.task);
        if (!r.task) {
          CHECK(pool.stats().closed);
          break;
        }
        CHECK(r.task.wait() == TaskState::Succeeded);
      }
      CHECK(first.task.wait() == TaskState::Succeeded);
    });
  while (started.load() != 8)
    std::this_thread::yield();
  pool.close();
  CHECK(pool.waitIdle(10s));
  for (auto& t : producers)
    t.join();
  CHECK(pool.stats().closed && pool.activeTasks().empty());
}

void rejectedPost() {
  std::shared_ptr<Gate> gate = std::make_shared<Gate>();
  EnginePool pool(
      2,
      [&](Engine& e, size_t i) {
        configure(e, i);
        EngineLimits limits;
        limits.max_pending_jobs = 1;
        e.setLimits(limits);
        e.registerAction("Gate", gate);
        e.prepareTemplate(
            "blocked",
            R"(<root BTCPP_format="4"><BehaviorTree ID="T"><Gate/></BehaviorTree></root>)");
      },
      {3, {}});
  auto a = pool.submitTemplate("blocked", {}, 0);
  CHECK(a.task);
  gate->entered.get_future().wait();
  auto b = pool.submitTemplate("ok", {}, 0);
  CHECK(b.task);
  TaskSpec spec;
  spec.task_id = "retry";
  CHECK(!pool.submitTemplate("ok", spec, 0).task);
  CHECK(!pool.findTask("retry") && pool.stats().active == 2);
  auto retry = pool.submitTemplate("ok", spec, 1);
  CHECK(retry.task && retry.task.wait() == TaskState::Succeeded);
  gate->release.set_value();
  CHECK(pool.waitIdle(10s));
  CHECK(pool.stats().peak == 3);
}

} // namespace
int main(int argc, char** argv) {
  if (argc == 2 && std::string(argv[1]) == "--soak") {
    const auto end = std::chrono::steady_clock::now() + 120s;
    size_t rounds = 0;
    do {
      admissionRace(0);
      admissionRace(17);
      closeRace();
      ++rounds;
    } while (std::chrono::steady_clock::now() < end);
    std::cout << "soak rounds=" << rounds << " fixed attempts=" << rounds * 512 << std::endl;
    return 0;
  }
  rejectedPost();
  admissionRace(0);
  admissionRace(17);
  closeRace();
  bool invalid = false;
  try {
    EnginePool pool(0, [](Engine&, size_t) {});
  } catch (const std::invalid_argument&) {
    invalid = true;
  }
  CHECK(invalid);
  parallelism();
  routing();
  limits();
  globalAdmission();
  ownership();
  buses();
  pauseResume();
  concurrent();
}
