#include <nebulabt/core/engine_pool.hpp>
#include <cstdlib>
#include <iostream>
#include <future>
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
} // namespace
int main() {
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
  concurrent();
}
