// Qt 宏兼容回归(1.5.0 P1):Qt 在 qobjectdefs.h 中 `#define slots`,
// TaskSpec 字段若叫 slots,Qt 工程包含 NebulaBT 头即编译失败。
// 1.5.0 已改名 TaskSpec::params;本文件在 `slots` 宏激活状态下包含
// 全部公共头并走一遍提交,保证不再引入该标识符。

#define slots
#define signals

#include <nebulabt/core/engine.hpp>
#include <nebulabt/core/journal.hpp>
#include <nebulabt/core/journal_file.hpp>
#include <nebulabt/core/pack.hpp>
#include <nebulabt/core/schema.hpp>
#include <nebulabt/core/scheduler.hpp>
#include <nebulabt/core/task.hpp>
#include <nebulabt/sdk/action.hpp>

#include <iostream>

using namespace nebulabt;

class Ok : public NebulaAction {
public:
  BT::PortsList providedPorts() const override { return {}; }
  BT::NodeStatus start(NebulaCtx&, const Done&) override {
    return BT::NodeStatus::SUCCESS;
  }
};

int main() {
  Engine engine;
  engine.registerAction("Ok", std::make_shared<Ok>());
  static const char* kXml = R"(
<root BTCPP_format="v4">
  <BehaviorTree ID="t"><Ok/></BehaviorTree>
</root>)";
  TaskSpec spec;
  spec.params = { { "user", "qt" } };
  auto task = engine.submitFromText(kXml, spec);
  if (task.empty()) {
    std::cerr << "submit rejected: " << task.error() << "\n";
    return 1;
  }
  if (task.wait() != TaskState::Succeeded) return 1;
  std::cout << "ok  qt macro compatibility (slots/signals defined)\n";
  return 0;
}
