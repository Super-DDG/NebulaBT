#include <nebulabt/core/engine.hpp>
#include <chrono>
#include <iostream>

using namespace nebulabt;
using namespace std::chrono_literals;

// Replace the simulated read with a driver supplied by the host.
AdapterPlugin sensor(std::shared_ptr<Executor> pool) {
  return {"Sensor", "1.0", [pool](AdapterBuilder& b) {
            b.blocking(
                "Read", pool,
                [device = b.instance()](const WorkContext&) {
                  std::cout << device << " reading: " << (device == "Front" ? 42 : 37) << " cm\n";
                  return WorkResult{};
                },
                {}, 2s);
          }};
}

int main() {
  auto pool = std::make_shared<ThreadPoolExecutor>(1, 4);
  Engine engine;
  auto plugin = sensor(pool);
  engine.installAdapter(plugin, "Front");
  engine.installAdapter(plugin, "Rear");
  auto task = engine.submitFromText(R"(<root BTCPP_format="4"><BehaviorTree ID="Scan">
 <Sequence><Front_Read/><Rear_Read/></Sequence>
 </BehaviorTree></root>)");
  return task && task.waitFor(5s) == TaskState::Succeeded ? 0 : 1;
}
