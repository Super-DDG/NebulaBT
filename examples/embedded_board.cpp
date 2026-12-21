// Simulated inputs and outputs. A host can replace each callback independently.
#include <nebulabt/adapters/embedded.hpp>
#include <iostream>

using namespace nebulabt;
using namespace nebulabt::embedded;
using namespace std::chrono_literals;

int main() {
  bool led = false;
  CanPayload sent;
  Board io;
  io.gpio_read = [](bool& high) {
    high = true;
    return Result::Ok;
  };
  io.gpio_write = [&](bool high) {
    led = high;
    return Result::Ok;
  };
  io.uart_read = [](UartPacket& packet) {
    packet.bytes[0] = 0x00;
    packet.bytes[1] = 0xAB;
    packet.size = 2;
    return Result::Ok;
  };
  io.can_id = {0x123, false};
  io.can_write = [&](CanId id, const CanPayload& frame) {
    sent = frame;
    std::cout << "CAN id=" << id.value << " bytes=" << frame.size << " LED=" << led << "\n";
    return Result::Ok;
  };

  Engine engine(std::make_shared<VirtualClock>());
  engine.setExternalLoop();
  engine.setLimits(limits());
  engine.installAdapter(board(io), "Panel");
  auto task = engine.submitFromText(R"(<root BTCPP_format="4"><BehaviorTree ID="Mirror">
 <Sequence>
   <Panel_GpioRead level="{switch_on}"/>
   <Panel_GpioWrite level="{switch_on}"/>
   <Panel_UartRead hex="{data}"/>
   <Panel_CanWrite hex="{data}"/>
 </Sequence>
 </BehaviorTree></root>)");
  if (!task)
    return 1;
  // A real host passes elapsed milliseconds from its main loop.
  for (int step = 0; step < 16; ++step) {
    auto stats = engine.advanceFrame(1, {4, 0us});
    if (!stats.ready_remaining)
      break;
  }
  return task.state() == TaskState::Succeeded && led && sent.size == 2 && sent.bytes[0] == 0 &&
                 sent.bytes[1] == 0xAB
             ? 0
             : 2;
}
