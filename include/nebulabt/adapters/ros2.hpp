#pragma once
#include "nebulabt/sdk/adapter.hpp"
#include <future>
#include <stdexcept>

namespace nebulabt::ros2 {
namespace detail {
inline WorkResult failure(const char* code, const char* message) {
  return {BT::NodeStatus::FAILURE, {{"__fail_code", code}, {"__fail_message", message}}};
}
inline WorkResult canceled() { return failure("ROS_CANCELED", "local ROS operation canceled"); }
} // namespace detail

/// The host spins the client. Each in-flight call occupies one bounded worker.
/// Encode returns a shared request, decode maps the response to status and output ports.
template <class Client, class Encode, class Decode>
void service(AdapterBuilder& builder, std::string name, std::shared_ptr<Executor> pool,
             std::shared_ptr<Client> client, Encode encode, Decode decode, BT::PortsList ports = {},
             std::chrono::milliseconds timeout = std::chrono::seconds(5)) {
  if (!client || timeout.count() <= 0)
    throw std::invalid_argument("ROS service requires a client and positive timeout");
  builder.blocking(
      std::move(name), std::move(pool),
      [client, encode, decode](const WorkContext& ctx) -> WorkResult {
        if (!client->service_is_ready())
          return detail::failure("ROS_UNAVAILABLE", "ROS service unavailable");
        auto request = encode(ctx);
        if (!request)
          return detail::failure("ROS_INVALID_REQUEST", "empty ROS request");
        if (ctx.cancellation.stopRequested())
          return detail::canceled();
        auto pending = client->async_send_request(request);
        // Give each activation its own request ID, including concurrent calls on one client.
        try {
          while (!ctx.cancellation.stopRequested()) {
            if (pending.wait_for(std::chrono::milliseconds(5)) == std::future_status::ready) {
              auto response = pending.get();
              if (ctx.cancellation.stopRequested())
                return detail::canceled();
              if (!response)
                return detail::failure("ROS_EMPTY_RESPONSE", "empty ROS response");
              return decode(*response);
            }
          }
        } catch (...) {
          client->remove_pending_request(pending.request_id);
          throw;
        }
        client->remove_pending_request(pending.request_id);
        return detail::canceled();
      },
      std::move(ports), timeout);
}

/// Success means publish returned. It does not acknowledge receipt or physical execution.
template <class Publisher, class Encode>
void publish(AdapterBuilder& builder, std::string name, std::shared_ptr<Executor> pool,
             std::shared_ptr<Publisher> publisher, Encode encode, BT::PortsList ports = {},
             std::chrono::milliseconds timeout = std::chrono::seconds(5)) {
  if (!publisher || timeout.count() <= 0)
    throw std::invalid_argument("ROS topic requires a publisher and positive timeout");
  builder.blocking(
      std::move(name), std::move(pool),
      [publisher, encode](const WorkContext& ctx) {
        auto message = encode(ctx);
        if (ctx.cancellation.stopRequested())
          return detail::canceled();
        publisher->publish(message);
        return WorkResult{};
      },
      std::move(ports), timeout);
}
} // namespace nebulabt::ros2
