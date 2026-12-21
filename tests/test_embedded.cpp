#include <nebulabt/adapters/embedded.hpp>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace nebulabt;
using namespace nebulabt::embedded;

#define CHECK(expr)                                                                                \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      std::cerr << __LINE__ << ": " #expr "\n";                                                    \
      std::exit(1);                                                                                \
    }                                                                                              \
  } while (false)

namespace {
std::string tree(const std::string& body) {
  return R"(<root BTCPP_format="4"><BehaviorTree ID="test">)" + body + "</BehaviorTree></root>";
}
template <class E, class F> void rejects(F f) {
  try {
    f();
  } catch (const E&) {
    return;
  }
  CHECK(false);
}
void run(Engine& engine, const std::string& xml, const std::string& failure = {}) {
  auto task = engine.submitFromText(tree(xml));
  CHECK(task);
  engine.poll();
  if (failure.empty()) {
    CHECK(task.state() == TaskState::Succeeded);
    return;
  }
  CHECK(task.state() == TaskState::Failed);
  auto errors = task.failures();
  CHECK(!errors.empty() && errors.front().code == failure);
}
void io() {
  auto owner = std::this_thread::get_id();
  int writes = 0;
  Board io;
  io.can_id = {0x1fffffff, true};
  io.can_read = [](CanId id, CanPayload& p) {
    CHECK(id.extended && id.value == 0x1fffffff);
    p.bytes[0] = 0;
    p.bytes[1] = 0xff;
    p.size = 2;
    return Result::Ok;
  };
  io.uart_write = [&](const UartPacket& p) {
    CHECK(owner == std::this_thread::get_id());
    CHECK((p.size == 2 && p.bytes[0] == 0 && p.bytes[1] == 255) ||
          (p.size == 256 && p.bytes.back() == 0xaa));
    ++writes;
    return Result::Ok;
  };
  io.can_write = [&](CanId id, const CanPayload& p) {
    CHECK(id.extended && id.value == 0x1fffffff && p.size == 8 && p.bytes.back() == 0xfe);
    ++writes;
    return Result::Ok;
  };
  io.uart_read = [](UartPacket& p) {
    p.size = 257;
    return Result::Ok;
  };
  io.gpio_write = [&](bool level) {
    CHECK(!level);
    ++writes;
    return Result::Ok;
  };
  io.gpio_read = [](bool&) { return Result::Busy; };
  Engine e(std::make_shared<VirtualClock>());
  e.setExternalLoop();
  e.setLimits(limits());
  CHECK(e.installAdapter(board(io)).nodes.size() == 6);
  run(e, R"(<Sequence><Board_CanRead hex="{rx}"/><Board_UartWrite hex="{rx}"/></Sequence>)");
  run(e, R"(<Board_CanWrite hex="00112233445566fe"/>)");
  run(e, "<Board_UartWrite hex=\"" + std::string(512, 'a') + "\"/>");
  run(e, R"(<Board_GpioWrite level="false"/>)");
  CHECK(writes == 4);
  run(e, R"(<Board_UartWrite hex="0"/>)", "IO_LENGTH");
  run(e, R"(<Board_UartWrite hex="GG"/>)", "IO_HEX");
  run(e, "<Board_UartWrite hex=\"" + std::string(514, 'a') + "\"/>", "IO_LENGTH");
  run(e, R"(<Board_CanWrite hex="001122334455667788"/>)", "IO_LENGTH");
  run(e, R"(<Board_GpioWrite level="{absent}"/>)", "IO_LEVEL");
  run(e, R"(<Board_UartRead hex="{rx}"/>)", "IO_LENGTH");
  run(e, R"(<Board_GpioRead level="{level}"/>)", "IO_BUSY");
  CHECK(writes == 4);
  Board other;
  other.gpio_write = [](bool) { return Result::Error; };
  CHECK(e.installAdapter(board(other), "Other").nodes.size() == 1);
  run(e, R"(<Other_GpioWrite level="true"/>)", "IO_ERROR");
  CHECK(writes == 4);
}
void bounds() {
  Engine e(std::make_shared<VirtualClock>());
  e.setExternalLoop();
  auto cap = limits();
  cap.max_active_tasks = 1;
  e.setLimits(cap);
  Board invalid;
  invalid.can_write = [](CanId, const CanPayload&) { return Result::Ok; };
  invalid.can_id = {0x800, false};
  rejects<std::invalid_argument>([&] { e.installAdapter(board(invalid)); });
  invalid.can_id = {0x20000000, true};
  rejects<std::invalid_argument>([&] { e.installAdapter(board(invalid)); });
  CHECK(e.adapters().empty());
  invalid.can_id = {0x7ff, false};
  e.installAdapter(board(invalid));
  auto xml = tree(R"(<Board_CanWrite hex="80"/>)");
  auto first = e.submitFromText(xml);
  CHECK(first && !e.submitFromText(xml));
  e.poll();
  CHECK(first.state() == TaskState::Succeeded);
  run(e, R"(<Board_CanWrite hex="80"/>)");
}
} // namespace
int main() {
  io();
  bounds();
}
