#include <nebulabt/adapters/ros2.hpp>
#include <nebulabt/testkit/manual_executor.hpp>
#include <nebulabt/core/engine.hpp>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace nebulabt;
using namespace std::chrono_literals;

#define CHECK(expr)                                                                                \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      std::cerr << __LINE__ << ": " #expr "\n";                                                    \
      std::exit(1);                                                                                \
    }                                                                                              \
  } while (false)

namespace {
std::string tree(const std::string& body) {
  return R"(<root BTCPP_format="4"><BehaviorTree ID="T">)" + body + "</BehaviorTree></root>";
}
template <class Predicate> void eventually(Predicate ready) {
  const auto deadline = std::chrono::steady_clock::now() + 10s;
  while (!ready()) {
    CHECK(std::chrono::steady_clock::now() < deadline);
    std::this_thread::sleep_for(1ms);
  }
}
void expectFailure(const TaskHandle& task, const std::string& code) {
  CHECK(task && task.waitFor(10s) == TaskState::Failed);
  const auto errors = task.failures();
  CHECK(!errors.empty() && errors.front().code == code);
}
struct Pending : std::future<std::shared_ptr<int>> {
  int64_t request_id;
};
struct Client {
  std::atomic<bool> ready{false};
  std::atomic<int> calls{0}, removed{0};
  std::promise<std::shared_ptr<int>> replies[3];
  bool service_is_ready() const { return ready.load(); }
  Pending async_send_request(std::shared_ptr<int> request) {
    CHECK(*request == 42);
    int index = calls++;
    CHECK(index < 3);
    return {replies[index].get_future(), index + 1};
  }
  void remove_pending_request(int64_t id) { removed.fetch_or(1 << id); }
};
struct Publisher {
  std::atomic<int> value{0};
  void publish(int n) { value.store(n); }
};
} // namespace
int main() {
  auto pool = std::make_shared<ThreadPoolExecutor>(2, 4);
  auto client = std::make_shared<Client>();
  auto pub = std::make_shared<Publisher>();
  Engine e;
  e.installAdapter(
      {"Bot", "1", [&](AdapterBuilder& b) {
         ros2::service(
             b, "Read", pool, client, [](const WorkContext&) { return std::make_shared<int>(42); },
             [](int result) { return WorkResult{BT::NodeStatus::SUCCESS, {{"reading", result}}}; },
             {BT::OutputPort<int>("reading")}, 500ms);
         ros2::publish(b, "Send", pool, pub,
                       [](const WorkContext& ctx) { return ctx.inputs.at("value").get<int>(); },
                       {BT::InputPort<int>("value")});
       }});
  auto read = tree("<Bot_Read/>");
  expectFailure(e.submitFromText(read), "ROS_UNAVAILABLE");
  client->ready = true;
  auto canceled = e.submitFromText(read);
  eventually([&] { return client->calls == 1; });
  auto success = e.submitFromText(
      tree(R"(<Sequence><Bot_Read reading="{r}"/><Bot_Send value="{r}"/></Sequence>)"));
  eventually([&] { return client->calls == 2; });
  CHECK(canceled.cancel() && canceled.waitFor(5s) == TaskState::Canceled);
  eventually([&] { return client->removed == 2; });
  client->replies[0].set_value(std::make_shared<int>(99));
  client->replies[1].set_value(std::make_shared<int>(17));
  CHECK(success.waitFor(5s) == TaskState::Succeeded && pub->value == 17);
  auto timed = e.submitFromText(read);
  expectFailure(timed, "WORK_DEADLINE");
  eventually([&] { return client->removed == 10; });
  client->replies[2].set_value(std::make_shared<int>(88));
  pool->close();
  CHECK(timed.state() == TaskState::Failed && canceled.state() == TaskState::Canceled &&
        pub->value == 17);
}
