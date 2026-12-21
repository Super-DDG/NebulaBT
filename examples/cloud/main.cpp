#include <nebulabt/adapters/cloud.hpp>
#include <nebulabt/core/engine.hpp>
#include <iostream>

using namespace nebulabt;
using namespace std::chrono_literals;

namespace {
std::string tree(const std::string& body) {
  return R"(<root BTCPP_format="4"><BehaviorTree ID="Order">)" + body + "</BehaviorTree></root>";
}
bool run(const std::string& base, const std::string& broker) {
  auto pool = std::make_shared<ThreadPoolExecutor>(2, 8);
  Engine engine;
  engine.installAdapter(
      {"Cloud", "1", [&](AdapterBuilder& b) {
         cloud::http(b, "Fetch", pool, base + "/order");
         cloud::http(b, "Submit", pool, base + "/submit", {cloud::Method::Post, 3});
         cloud::mqttPublish(b, "Notify", pool, broker + "/orders/ready");
         cloud::http(b, "Reject", pool, base + "/reject", {cloud::Method::Get, 3});
         cloud::http(b, "Busy", pool, base + "/busy", {cloud::Method::Get, 3});
         cloud::http(b, "Large", pool, base + "/large", {cloud::Method::Get, 1, 2s, 8});
         cloud::http(b, "Slow", pool, base + "/slow", {cloud::Method::Get, 1, 150ms});
         cloud::http(b, "Wait", pool, base + "/wait");
       }});
  auto task = engine.submitFromText(tree(R"(<Sequence>
 <Cloud_Fetch body="{order}"/>
 <Cloud_Submit payload="{order}" key="order-42" body="{receipt}"/>
 <Cloud_Notify payload="{receipt}"/>
 </Sequence>)"));
  if (!task || task.waitFor(10s) != TaskState::Succeeded)
    return false;
  auto failed = [&](const std::string& xml, const std::string& code) {
    auto t = engine.submitFromText(tree(xml));
    return t && t.waitFor(5s) == TaskState::Failed && !t.failures().empty() &&
           t.failures().front().code == code;
  };
  if (!failed(R"(<Cloud_Submit payload="unsafe"/>)", "HTTP_KEY") ||
      !failed(R"(<Cloud_Submit payload="unsafe" key="bad key"/>)", "HTTP_KEY") ||
      !failed("<Cloud_Busy/>", "HTTP_STATUS") || !failed("<Cloud_Reject/>", "HTTP_STATUS") ||
      !failed("<Cloud_Large/>", "HTTP_RESPONSE_LIMIT") || !failed("<Cloud_Slow/>", "WORK_DEADLINE"))
    return false;
  auto wait = engine.submitFromText(tree("<Cloud_Wait/>"));
  if (!wait)
    return false;
  std::cout << "waiting" << std::endl;
  std::string signal;
  if (!std::getline(std::cin, signal) || signal != "cancel")
    return false;
  return wait.cancel() && wait.waitFor(5s) == TaskState::Canceled;
}
} // namespace
int main(int argc, char** argv) {
  if (argc != 3 || curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
    return 1;
  bool ok = run(argv[1], argv[2]);
  curl_global_cleanup();
  return ok ? 0 : 2;
}
