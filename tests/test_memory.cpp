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
const char* xml =
    R"(<root BTCPP_format="4"><BehaviorTree ID="T"><AlwaysSuccess/></BehaviorTree></root>)";

void shrink() {
  Engine engine(std::make_shared<VirtualClock>());
  engine.setExternalLoop();
  TaskSpec a, b;
  a.task_id = "first";
  a.params["data"] = std::string(65536, 'x');
  b.task_id = "last";
  b.params["data"] = "latest";
  auto first = engine.submitFromText(xml, a);
  auto last = engine.submitFromText(xml, b);
  engine.poll();
  CHECK(first.state() == TaskState::Succeeded && last.state() == TaskState::Succeeded);
  EngineLimits limits;
  limits.max_retained_blackboards = 1;
  engine.setLimits(limits);
  TaskSpec child;
  child.inherit_blackboard_from = "first";
  CHECK(!engine.submitFromText(xml, child));
  child.inherit_blackboard_from = "last";
  auto inherited = engine.submitFromText(xml, child);
  CHECK(inherited);
  limits.max_retained_blackboards = 0;
  engine.setLimits(limits);
  limits.max_retained_blackboards = 64;
  engine.setLimits(limits);
  CHECK(!engine.submitFromText(xml, child));
  engine.poll();
  CHECK(inherited.state() == TaskState::Succeeded);
  CHECK(inherited.explain(true)["blackboard"]["data"] == "latest");
  CHECK(first.explain(true)["blackboard"]["data"] == a.params["data"]);
}

struct Echo final : NebulaAction {
  BT::PortsList providedPorts() const override { return {BT::InputPort<int>("value")}; }
  BT::NodeStatus start(NebulaCtx& ctx, const Done&) override {
    return ctx.in<int>("value") == 42 ? BT::NodeStatus::SUCCESS : BT::NodeStatus::FAILURE;
  }
};
void documents() {
  Engine engine(std::make_shared<VirtualClock>());
  engine.setExternalLoop();
  engine.registerAction("Echo", std::make_shared<Echo>());
  const auto nested = R"(<root BTCPP_format="4" main_tree_to_execute="Main">
 <BehaviorTree ID="Main"><SubTree ID="Child"/></BehaviorTree>
 <BehaviorTree ID="Child"><Echo value="42"/></BehaviorTree></root>)";
  auto first = engine.submitFromText(nested);
  CHECK(first);
  CHECK(!engine.submitFromText(
      R"(<root BTCPP_format="4"><BehaviorTree ID="Other"><SubTree ID="Child"/></BehaviorTree></root>)"));
  CHECK(!engine.submitFromText("<bad>"));
  CHECK(engine.validate(nested).empty());
  auto second = engine.submitFromText(nested);
  CHECK(second);
  // Both trees must still own valid port metadata after later parses.
  engine.poll();
  CHECK(first.state() == TaskState::Succeeded && second.state() == TaskState::Succeeded);
  auto group = engine.submitGroup({{{"a", nested}, {"b", nested, {"a"}}}});
  CHECK(group);
  engine.poll();
  CHECK(group.state() == TaskState::Succeeded);
}
} // namespace
int main() {
  shrink();
  documents();
}
