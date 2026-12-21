#pragma once
#include "nebulabt/core/engine.hpp"
#include <array>
#include <stdexcept>

namespace nebulabt::embedded {

/// Busy means no transfer occurred. Never retry an uncertain partial write automatically.
enum class Result { Ok, Busy, Error };

template <size_t Capacity> struct Packet {
  std::array<uint8_t, Capacity> bytes{};
  size_t size = 0;
};
using UartPacket = Packet<256>;
using CanPayload = Packet<8>;

/// One host-bound classic CAN identifier. The driver filters received frames by this ID.
struct CanId {
  uint32_t value = 0;
  bool extended = false;
};

/// Supply only the operations the tree may invoke. Calls must return without blocking.
/// Drivers must copy data before returning and must not retain packet references.
struct Board {
  std::function<Result(bool&)> gpio_read;
  std::function<Result(bool)> gpio_write;
  std::function<Result(UartPacket&)> uart_read;
  std::function<Result(const UartPacket&)> uart_write;
  CanId can_id;
  std::function<Result(CanId, CanPayload&)> can_read;
  std::function<Result(CanId, const CanPayload&)> can_write;
};

/// Starting point for a small Linux board. These are count limits, not a byte quota.
inline EngineLimits limits() {
  EngineLimits value;
  value.max_active_tasks = 16;
  value.max_pending_jobs = 32;
  value.max_pending_timers = 64;
  value.max_journal_events = 64;
  value.max_retained_blackboards = 0;
  value.max_signal_keys = 32;
  value.max_events = 64;
  value.max_state_keys = 32;
  return value;
}

namespace detail {
using Status = BT::NodeStatus;
inline Status fail(NebulaCtx& ctx, const char* code, const char* message) {
  ctx.fail(code, message);
  return Status::FAILURE;
}
inline Status finish(NebulaCtx& ctx, Result result) {
  if (result == Result::Ok)
    return Status::SUCCESS;
  if (result == Result::Busy)
    return fail(ctx, "IO_BUSY", "device not ready");
  return fail(ctx, "IO_ERROR", "driver reported failure");
}
class Operation final : public NebulaAction {
public:
  using Run = std::function<Status(NebulaCtx&)>;
  Operation(BT::PortsList ports, Run run) : ports_(std::move(ports)), run_(std::move(run)) {}
  BT::PortsList providedPorts() const override { return ports_; }
  Status start(NebulaCtx& ctx, const Done&) override { return run_(ctx); }

private:
  BT::PortsList ports_;
  Run run_;
};
inline int digit(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}
template <class P, class Read> void reader(AdapterBuilder& b, std::string name, Read read) {
  auto run = [read](NebulaCtx& ctx) {
    P packet;
    auto result = read(packet);
    if (result != Result::Ok)
      return finish(ctx, result);
    if (packet.size > packet.bytes.size())
      return fail(ctx, "IO_LENGTH", "driver returned oversized packet");
    constexpr char digits[] = "0123456789ABCDEF";
    std::string hex;
    hex.reserve(packet.size * 2);
    for (size_t i = 0; i < packet.size; ++i) {
      hex += digits[packet.bytes[i] >> 4];
      hex += digits[packet.bytes[i] & 15];
    }
    ctx.out("hex", hex);
    return Status::SUCCESS;
  };
  b.action(std::move(name),
           std::make_shared<Operation>(BT::PortsList{BT::OutputPort<std::string>("hex")}, run));
}
template <class P, class Write> void writer(AdapterBuilder& b, std::string name, Write write) {
  auto run = [write](NebulaCtx& ctx) {
    P packet;
    auto hex = ctx.in<std::string>("hex");
    if (hex.empty() || hex.size() % 2 || hex.size() > packet.bytes.size() * 2)
      return fail(ctx, "IO_LENGTH", "expected nonempty byte pairs within packet capacity");
    for (size_t i = 0; i < hex.size(); i += 2) {
      int hi = digit(hex[i]), lo = digit(hex[i + 1]);
      if (hi < 0 || lo < 0)
        return fail(ctx, "IO_HEX", "invalid hex digit");
      packet.bytes[packet.size++] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return finish(ctx, write(packet));
  };
  b.action(std::move(name),
           std::make_shared<Operation>(BT::PortsList{BT::InputPort<std::string>("hex")}, run));
}
} // namespace detail

inline AdapterPlugin board(Board driver) {
  return {"Board", "1", [d = std::move(driver)](AdapterBuilder& b) {
            if ((d.can_read || d.can_write) &&
                d.can_id.value > (d.can_id.extended ? 0x1FFFFFFFu : 0x7FFu))
              throw std::invalid_argument("CAN identifier out of range");
            if (d.gpio_read) {
              auto read = [fn = d.gpio_read](NebulaCtx& ctx) {
                bool value = false;
                auto result = fn(value);
                if (result == Result::Ok)
                  ctx.out("level", value);
                return detail::finish(ctx, result);
              };
              b.action("GpioRead", std::make_shared<detail::Operation>(
                                       BT::PortsList{BT::OutputPort<bool>("level")}, read));
            }
            if (d.gpio_write) {
              auto write = [fn = d.gpio_write](NebulaCtx& ctx) {
                auto inputs = ctx.inputsJson();
                auto it = inputs.find("level");
                if (it != inputs.end()) {
                  if (it->is_boolean())
                    return detail::finish(ctx, fn(it->get<bool>()));
                  if (*it == "true" || *it == "1")
                    return detail::finish(ctx, fn(true));
                  if (*it == "false" || *it == "0")
                    return detail::finish(ctx, fn(false));
                }
                return detail::fail(ctx, "IO_LEVEL", "expected true, false, 1 or 0");
              };
              b.action("GpioWrite", std::make_shared<detail::Operation>(
                                        BT::PortsList{BT::InputPort<bool>("level")}, write));
            }
            if (d.uart_read)
              detail::reader<UartPacket>(b, "UartRead", d.uart_read);
            if (d.uart_write)
              detail::writer<UartPacket>(b, "UartWrite", d.uart_write);
            if (d.can_read)
              detail::reader<CanPayload>(
                  b, "CanRead",
                  [id = d.can_id, fn = d.can_read](CanPayload& p) { return fn(id, p); });
            if (d.can_write)
              detail::writer<CanPayload>(
                  b, "CanWrite",
                  [id = d.can_id, fn = d.can_write](const CanPayload& p) { return fn(id, p); });
          }};
}
} // namespace nebulabt::embedded
