#include <nebulabt/core/engine.hpp>
#include <filesystem>
#include <fstream>
#include <sys/wait.h>
#include <unistd.h>
#include <csignal>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <thread>

using namespace nebulabt;
using namespace std::chrono_literals;
using S = TaskState;
using C = ChildStatus;

#define CHECK(expr)                                                                                \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      std::cerr << __LINE__ << ": " #expr "\n";                                                    \
      std::exit(1);                                                                                \
    }                                                                                              \
  } while (false)

namespace {
std::string tree(const std::string& body) {
  return R"(<root BTCPP_format="4"><BehaviorTree ID="t">)" + body + "</BehaviorTree></root>";
}
const auto ok = tree("<AlwaysSuccess/>");
using Json = nlohmann::json;
struct FaultStore final : GroupStore {
  std::shared_ptr<GroupStore> base;
  int fail = 0;
  int crash = 0;
  struct Session final : GroupSession {
    std::unique_ptr<GroupSession> inner;
    int fail, crash, writes = 0;
    explicit Session(FaultStore& store)
        : inner(store.base->open()), fail(store.fail), crash(store.crash) {}
    std::optional<Json> load() override { return inner->load(); }
    void save(const Json& data) override {
      if (++writes == fail)
        throw std::runtime_error("injected write failure");
      inner->save(data);
      if (writes == crash)
        std::raise(SIGKILL);
    }
  };
  std::unique_ptr<GroupSession> open() override { return std::make_unique<Session>(*this); }
};

class Effect final : public NebulaAction {
  std::string path;
  bool crash;

public:
  Effect(std::string p, bool kill) : path(std::move(p)), crash(kill) {}
  BT::PortsList providedPorts() const override { return {}; }
  BT::NodeStatus start(NebulaCtx&, const Done&) override {
    std::ofstream(path, std::ios::app) << "x";
    if (crash)
      std::raise(SIGKILL);
    return BT::NodeStatus::SUCCESS;
  }
};
TaskGroup workflow() {
  return {{{"prepare", ok}, {"device", tree("<Effect/>"), {"prepare"}}, {"ship", ok, {"device"}}}};
}

// Crash after intent (4), after the external effect (0), or after commit (5).
void crashCase(const std::string& file, int boundary) {
  auto store = std::make_shared<FaultStore>();
  store->base = fileGroupStore(file);
  auto marker = file + ".effect";
  auto pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    store->crash = boundary;
    Engine engine;
    engine.setExternalLoop(true);
    engine.registerAction("Effect", std::make_shared<Effect>(marker, boundary == 0));
    auto h = engine.submitGroup(workflow(), {store, "order"});
    engine.poll();
    _exit(2);
  }
  int status = 0;
  CHECK(waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
  Engine e;
  e.setExternalLoop(true);
  e.registerAction("Effect", std::make_shared<Effect>(marker, false));
  GroupRecovery opts{store, "order", RecoveryMode::Resume};
  CHECK(!e.submitGroup(workflow(), {store, "order"}));
  auto drift = workflow();
  drift.tasks[0].spec.params["x"] = 1;
  CHECK(!e.submitGroup(drift, opts));
  if (boundary != 5) {
    auto unknown = e.submitGroup(workflow(), opts);
    CHECK(!unknown && unknown.error().find("UNKNOWN_OUTCOME: device") != std::string::npos);
    CHECK(e.activeTasks().empty());
  }
  int queries = 0;
  opts.reconcile = [&](const UncertainChild& child) {
    ++queries;
    CHECK(child.name == "device" && child.group_id == "order" && child.attempt == 1);
    CHECK(child.task_id == "dag/5/order/device");
    return std::filesystem::exists(marker) ? Resolution::Succeeded : Resolution::Retry;
  };
  auto run = e.submitGroup(workflow(), opts);
  CHECK(run);
  e.poll();
  CHECK(run.state() == S::Succeeded && queries == (boundary == 5 ? 0 : 1));
  auto rows = run.results();
  CHECK(rows[0].restored && !rows[0].task);
  CHECK(rows[1].attempt == (boundary == 4 ? 2 : 1) && rows[1].restored == (boundary != 4));
  CHECK(rows[2].task && rows[2].status == C::Succeeded);
  auto again = e.submitGroup(workflow(), opts);
  e.poll();
  CHECK(again.state() == S::Succeeded && again.results()[2].restored);
  CHECK(std::filesystem::file_size(marker) == 1);
}

void parallelRecovery(const std::string& file) {
  auto store = std::make_shared<FaultStore>();
  store->base = fileGroupStore(file);
  TaskGroup plan{{{"a", ok}, {"b", ok}, {"join", ok, {"a", "b"}}}};
  auto pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    store->crash = 3;
    Engine e;
    e.setExternalLoop(true);
    auto h = e.submitGroup(plan, {store, "parallel"});
    e.poll();
    _exit(2);
  }
  int status = 0;
  CHECK(waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
  Engine e;
  GroupRecovery opts{store, "parallel", RecoveryMode::Resume};
  opts.reconcile = [](const UncertainChild& c) {
    return c.name == "a" ? Resolution::Retry : Resolution::Unknown;
  };
  CHECK(!e.submitGroup(plan, opts));
  CHECK(e.activeTasks().empty());
  int queries = 0;
  opts.reconcile = [&](const UncertainChild& c) {
    ++queries;
    return c.name == "a" ? Resolution::Succeeded : Resolution::Retry;
  };
  auto group = e.submitGroup(plan, opts);
  CHECK(group && group.waitFor(3s) == S::Succeeded && queries == 2);
  auto r = group.results();
  CHECK(r[0].restored && r[1].attempt == 2 && r[2].task.state() == S::Succeeded);
}
void failures(const std::string& dir) {
  Engine e;
  e.setExternalLoop(true);
  TaskGroup plan{{{"a", ok}, {"b", ok, {"a"}}}};
  for (int n : {1, 2, 3}) {
    auto store = std::make_shared<FaultStore>();
    store->base = fileGroupStore(dir + "/fault" + std::to_string(n));
    store->fail = n;
    GroupRecovery opts{store, "job"};
    auto h = e.submitGroup(plan, opts);
    if (n == 1) {
      CHECK(!h);
      continue;
    }
    e.poll();
    CHECK(h && h.state() == S::Failed && !h.persistenceError().empty());
    CHECK(h.results()[1].status == C::Skipped && e.activeTasks().empty());
    store->fail = 0;
    opts.mode = RecoveryMode::Resume;
    if (n == 3) {
      CHECK(!e.submitGroup(plan, opts));
      opts.reconcile = [](const UncertainChild&) { return Resolution::Failed; };
    }
    auto resumed = e.submitGroup(plan, opts);
    e.poll();
    CHECK(resumed && resumed.state() == (n == 3 ? S::Failed : S::Succeeded));
  }
}

void cancellation(const std::string& path) {
  Engine e;
  e.setExternalLoop(true);
  TaskGroup plan{{{"wait", tree(R"(<WaitForSignal key="stop"/>)")}, {"later", ok, {"wait"}}}};
  GroupRecovery opts{fileGroupStore(path), "cancel"};
  CHECK(!e.submitGroup(plan, {}));
  auto inherited = plan;
  inherited.tasks[1].spec.inherit_blackboard_from = "wait";
  CHECK(!e.submitGroup(inherited, opts));
  auto h = e.submitGroup(plan, opts);
  e.poll();
  opts.mode = RecoveryMode::Resume;
  CHECK(!e.submitGroup(plan, opts));
  CHECK(h.cancel());
  e.poll();
  CHECK(h.join() == S::Canceled);
  auto r = e.submitGroup(plan, opts);
  e.poll();
  CHECK(r && r.state() == S::Canceled && r.results()[1].status == C::Skipped);
  std::filesystem::resize_file(path, 9);
  CHECK(!e.submitGroup(plan, opts));
  opts.mode = RecoveryMode::Create;
  CHECK(!e.submitGroup(plan, opts));
}
} // namespace
int main() {
  char temp[] = "/tmp/nebulabt-m07-XXXXXX";
  CHECK(mkdtemp(temp));
  std::string dir = temp;
  for (int n : {4, 0, 5})
    crashCase(dir + "/crash" + std::to_string(n), n);
  parallelRecovery(dir + "/parallel");
  failures(dir);
  cancellation(dir + "/cancel");
  std::filesystem::remove_all(dir);
}
