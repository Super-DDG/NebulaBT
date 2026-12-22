#include <thread>
#include <vector>
#include <fstream>
#include <filesystem>
#include <nebulabt/core/engine.hpp>
#include <cstdlib>
#include <iostream>
using namespace nebulabt;

#define CHECK(expr)                                                                                \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      std::cerr << __LINE__ << ": " #expr "\n";                                                    \
      std::exit(1);                                                                                \
    }                                                                                              \
  } while (false)

namespace {
const char* success =
    R"(<root BTCPP_format="4"><BehaviorTree ID="T"><AlwaysSuccess/></BehaviorTree></root>)";
const char* failure =
    R"(<root BTCPP_format="4"><BehaviorTree ID="T"><AlwaysFailure/></BehaviorTree></root>)";

void lifecycle() {
  TaskHandle original;
  {
    Engine e(std::make_shared<VirtualClock>());
    e.setExternalLoop();
    CHECK(!e.submitTemplate("job"));
    e.prepareTemplate("job", success);
    for (auto name : {"", "job"}) {
      bool rejected = false;
      try {
        e.prepareTemplate(name, *name ? "<bad/>" : success);
      } catch (const std::exception&) {
        rejected = true;
      }
      CHECK(rejected);
    }
    original = e.submitTemplate("job");
    e.prepareTemplate("job", failure);
    auto replaced = e.submitTemplate("job");
    CHECK(e.removeTemplate("job"));
    CHECK(!e.removeTemplate("job"));
    CHECK(!e.submitTemplate("job"));
    e.poll();
    CHECK(original.state() == TaskState::Succeeded);
    CHECK(replaced.state() == TaskState::Failed);
  }
  CHECK(original.state() == TaskState::Succeeded);
  CHECK(original.explain(true).is_object());
}
struct Hold final : NebulaAction {
  BT::PortsList providedPorts() const override { return {}; }
  BT::NodeStatus start(NebulaCtx&, const Done&) override { return BT::NodeStatus::RUNNING; }
};
void independentCancellation() {
  Engine engine(std::make_shared<VirtualClock>());
  engine.setExternalLoop();
  engine.registerAction("Hold", std::make_shared<Hold>());
  engine.prepareTemplate(
      "hold", R"(<root BTCPP_format="4"><BehaviorTree ID="T"><Hold/></BehaviorTree></root>)");
  auto a = engine.submitTemplate("hold");
  auto b = engine.submitTemplate("hold");
  CHECK(a && b);
  engine.poll();
  CHECK(engine.removeTemplate("hold"));
  CHECK(a.cancel());
  engine.poll();
  CHECK(a.state() == TaskState::Canceled);
  CHECK(b.state() == TaskState::Running);
  CHECK(b.cancel());
  engine.poll();
  CHECK(b.state() == TaskState::Canceled);
}
struct Verify final : NebulaAction {
  BT::PortsList providedPorts() const override { return {BT::InputPort<int>("value")}; }
  BT::NodeStatus start(NebulaCtx& ctx, const Done&) override {
    return ctx.in<int>("value") == 42 ? BT::NodeStatus::SUCCESS : BT::NodeStatus::FAILURE;
  }
};
void concurrent() {
  Engine e(std::make_shared<VirtualClock>());
  e.setExternalLoop();
  e.registerAction("Verify", std::make_shared<Verify>());
  auto path = std::filesystem::absolute("template-child-test.xml");
  CHECK(!std::filesystem::exists(path));
  std::ofstream(path)
      << R"(<root BTCPP_format="4"><BehaviorTree ID="Child"><Verify value="42"/></BehaviorTree></root>)";
  auto xml = R"(<root BTCPP_format="4" main_tree_to_execute="Main"><include path=")" +
             path.string() +
             R"("/><BehaviorTree ID="Main"><SubTree ID="Child"/></BehaviorTree></root>)";
  e.prepareTemplate("job", xml);
  CHECK(std::filesystem::remove(path));
  std::vector<TaskHandle> handles(256);
  std::vector<std::thread> threads;
  for (size_t i = 0; i < 4; ++i)
    threads.emplace_back([&, i] {
      for (size_t j = i; j < handles.size(); j += 4) {
        TaskSpec spec;
        spec.params["label"] = std::to_string(j);
        handles[j] = e.submitTemplate("job", spec);
        CHECK(handles[j]);
      }
    });
  for (auto& t : threads)
    t.join();
  CHECK(e.removeTemplate("job"));
  e.poll();
  for (size_t j = 0; j < handles.size(); ++j) {
    CHECK(handles[j].state() == TaskState::Succeeded);
    CHECK(handles[j].explain(true)["blackboard"]["label"] == std::to_string(j));
  }
}
} // namespace
int main() {
  lifecycle();
  independentCancellation();
  concurrent();
}
