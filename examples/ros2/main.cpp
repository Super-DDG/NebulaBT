#include <nebulabt/adapters/ros2.hpp>
#include <nebulabt/core/engine.hpp>
#include <rclcpp/rclcpp.hpp>
#include <std_msgs/msg/string.hpp>
#include <std_srvs/srv/trigger.hpp>
#include <atomic>
#include <iostream>
#include <thread>

using namespace std::chrono_literals;
using Trigger = std_srvs::srv::Trigger;
using Message = std_msgs::msg::String;

int main(int argc, char** argv) {
  rclcpp::init(argc, argv);
  auto node = std::make_shared<rclcpp::Node>("nebula_loopback");
  std::atomic<bool> received{false};
  auto server = node->create_service<Trigger>(
      "~/inspect", [](Trigger::Request::SharedPtr, Trigger::Response::SharedPtr response) {
        response->success = true;
        response->message = "inspection complete";
      });
  auto client = node->create_client<Trigger>("~/inspect");
  auto sub = node->create_subscription<Message>("~/report", 10, [&](Message::SharedPtr msg) {
    received.store(msg->data == "inspection complete");
  });
  auto pub = node->create_publisher<Message>("~/report", 10);
  auto pool = std::make_shared<nebulabt::ThreadPoolExecutor>(2, 8);
  nebulabt::Engine engine;
  engine.installAdapter(
      {"Robot", "1", [&](nebulabt::AdapterBuilder& b) {
         nebulabt::ros2::service(
             b, "Inspect", pool, client,
             [](const nebulabt::WorkContext&) { return std::make_shared<Trigger::Request>(); },
             [](const Trigger::Response& response) {
               return nebulabt::WorkResult{response.success ? BT::NodeStatus::SUCCESS
                                                            : BT::NodeStatus::FAILURE,
                                           {{"report", response.message}}};
             },
             {BT::OutputPort<std::string>("report")});
         nebulabt::ros2::publish(b, "Report", pool, pub,
                                 [](const nebulabt::WorkContext& ctx) {
                                   Message msg;
                                   msg.data = ctx.inputs.at("text").get<std::string>();
                                   return msg;
                                 },
                                 {BT::InputPort<std::string>("text")});
       }});
  // This host owns ROS dispatch. Never block the ROS callback thread on a task.
  rclcpp::executors::SingleThreadedExecutor executor;
  executor.add_node(node);
  const auto limit = std::chrono::steady_clock::now() + 10s;
  while (!client->service_is_ready() || !pub->get_subscription_count()) {
    if (std::chrono::steady_clock::now() >= limit) {
      std::cerr << "ROS discovery timed out\n";
      rclcpp::shutdown();
      return 1;
    }
    executor.spin_some();
    std::this_thread::sleep_for(10ms);
  }
  auto task = engine.submitFromText(R"(<root BTCPP_format="4"><BehaviorTree ID="Inspection">
 <Sequence><Robot_Inspect report="{result}"/><Robot_Report text="{result}"/></Sequence>
 </BehaviorTree></root>)");
  const auto deadline = std::chrono::steady_clock::now() + 8s;
  while (task && !received.load() && std::chrono::steady_clock::now() < deadline) {
    executor.spin_some();
    std::this_thread::sleep_for(2ms);
  }
  bool ok = task && task.waitFor(1s) == nebulabt::TaskState::Succeeded && received.load();
  if (task && !ok)
    task.cancel();
  pool->close();
  rclcpp::shutdown();
  std::cout << (ok ? "inspection complete" : "loopback failed") << '\n';
  return ok ? 0 : 2;
}
