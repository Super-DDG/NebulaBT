#include <nebulabt/core/engine.hpp>
#include <nebulabt/core/journal_file.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <stdexcept>

using namespace nebulabt;
using namespace std::chrono_literals;
using BT::NodeStatus;
using nlohmann::json;

#define CHECK(condition)                                                       \
  do {                                                                         \
    if (!(condition)) {                                                        \
      std::cerr << __func__ << ':' << __LINE__ << ": " #condition "\n";         \
      std::exit(1);                                                            \
    }                                                                          \
  } while (false)

class Action : public NebulaAction {
public:
  using Start = std::function<NodeStatus(NebulaCtx&, const Done&)>;
  Action(Start start, BT::PortsList ports)
      : start_(std::move(start)), ports_(std::move(ports)) {}
  BT::PortsList providedPorts() const override { return ports_; }
  NodeStatus start(NebulaCtx& ctx, const Done& done) override {
    return start_(ctx, done);
  }

private:
  Start start_;
  BT::PortsList ports_;
};

void addAction(Engine& engine, const std::string& name, Action::Start start,
               BT::PortsList ports = {}) {
  engine.registerAction(name, std::make_shared<Action>(std::move(start), std::move(ports)));
}

std::string tree(const std::string& body) {
  return "<root BTCPP_format=\"4\"><BehaviorTree ID=\"test\">" + body +
         "</BehaviorTree></root>";
}

template<typename T>
void ready(std::future<T>& future) {
  CHECK(future.wait_for(2s) == std::future_status::ready);
}

void testBackpressure() {
  std::promise<Done> completing, canceling;
  std::promise<void> blocked, release;
  auto complete = completing.get_future();
  auto cancel = canceling.get_future();
  auto entered = blocked.get_future();
  auto gate = release.get_future();
  Engine engine;
  addAction(engine, "Completing", [&](auto&, const Done& done) {
    completing.set_value(done);
    return NodeStatus::RUNNING;
  });
  addAction(engine, "Canceling", [&](auto&, const Done& done) {
    canceling.set_value(done);
    return NodeStatus::RUNNING;
  });
  addAction(engine, "Block", [&](auto&, const Done&) {
    blocked.set_value();
    gate.wait();
    return NodeStatus::SUCCESS;
  });
  EngineLimits limits;
  limits.max_pending_jobs = 1;
  engine.setLimits(limits);
  auto completed = engine.submitFromText(tree("<Completing/>"));
  CHECK(completed);
  ready(complete);
  auto canceled = engine.submitFromText(tree("<Canceling/>"));
  CHECK(canceled);
  ready(cancel);
  CHECK(engine.submitFromText(tree("<Block/>")));
  ready(entered);
  auto queued = engine.submitFromText(tree("<AlwaysSuccess/>"));
  CHECK(queued);
  CHECK(!engine.submitFromText(tree("<AlwaysSuccess/>")));
  complete.get()(NodeStatus::SUCCESS, {});
  CHECK(canceled.cancel());
  release.set_value();
  CHECK(queued.waitFor(2s) == TaskState::Succeeded);
  CHECK(completed.waitFor(2s) == TaskState::Succeeded);
  CHECK(canceled.waitFor(2s) == TaskState::Canceled);
}

void testDeadlineAdmission() {
  Engine engine(std::make_shared<VirtualClock>());
  addAction(engine, "Pending", [](auto&, const Done&) { return NodeStatus::RUNNING; });
  EngineLimits limits;
  limits.max_pending_timers = 1;
  engine.setLimits(limits);
  TaskSpec deadline;
  deadline.timeout_ms = 1000;
  auto first = engine.submitFromText(tree("<Pending/>"), deadline);
  CHECK(first);
  TaskSpec other;
  other.timeout_ms = 10;
  auto denied = engine.submitFromText(tree("<Pending/>"), other);
  CHECK(!denied && denied.error().find("timer capacity") != std::string::npos);
  CHECK(first.cancel());
  CHECK(first.waitFor(2s) == TaskState::Canceled);
  auto second = engine.submitFromText(tree("<Pending/>"), other);
  CHECK(second);
  engine.advanceTime(10);
  CHECK(second.state() == TaskState::Failed);
  CHECK(second.failures().front().code == "TASK_TIMEOUT");
}

void testActivationIdentity() {
  std::promise<Done> first, second, reused;
  auto earlier = first.get_future();
  auto later = second.get_future();
  auto nextRun = reused.get_future();
  int calls = 0;
  Engine engine(std::make_shared<VirtualClock>());
  addAction(engine, "Pending", [&](auto&, const Done& done) {
    switch (++calls) {
      case 1: first.set_value(done); break;
      case 2: second.set_value(done); break;
      case 3: reused.set_value(done); break;
    }
    return NodeStatus::RUNNING;
  });
  TaskSpec spec;
  spec.task_id = "same-id";
  auto original = engine.submitFromText(tree("<Repeat num_cycles=\"2\"><Pending/></Repeat>"), spec);
  CHECK(original);
  ready(earlier);
  auto duplicate = engine.submitFromText(tree("<AlwaysSuccess/>"), spec);
  CHECK(!duplicate && duplicate.error().find("already active") != std::string::npos);
  const auto old = earlier.get();
  old(NodeStatus::SUCCESS, {});
  ready(later);
  old(NodeStatus::SUCCESS, {});
  engine.advanceTime(0);
  CHECK(original.state() == TaskState::Running);
  CHECK(original.cancel());
  CHECK(original.waitFor(2s) == TaskState::Canceled);

  auto newTask = engine.submitFromText(tree("<Pending/>"), spec);
  CHECK(newTask);
  ready(nextRun);
  later.get()(NodeStatus::SUCCESS, {});
  engine.advanceTime(0);
  CHECK(newTask.state() == TaskState::Running);
  nextRun.get()(NodeStatus::SUCCESS, {});
  CHECK(newTask.waitFor(2s) == TaskState::Succeeded);
}

void testCheckpointTypes() {
  const json object{{"qty", 2}};
  const json array = json::array({"a", "b"});
  const std::vector<std::string> strings{"a", "b"};
  int calls = 0;
  Engine engine;
  addAction(engine, "Produce", [&](auto& ctx, const Done&) {
    ++calls;
    ctx.out("object", object);
    ctx.out("array", array);
    ctx.out("null_json", json(nullptr));
    ctx.out("strings", strings);
    return NodeStatus::SUCCESS;
  }, {BT::OutputPort<json>("object"), BT::OutputPort<json>("array"),
      BT::OutputPort<json>("null_json"), BT::OutputPort<std::vector<std::string>>("strings")});
  addAction(engine, "Read", [&](NebulaCtx& ctx, const Done&) {
    CHECK(ctx.in<json>("object") == object);
    CHECK(ctx.in<json>("array") == array);
    CHECK(ctx.in<json>("null_json", "missing").is_null());
    CHECK(ctx.in<std::vector<std::string>>("strings") == strings);
    return NodeStatus::SUCCESS;
  }, {BT::InputPort<json>("object"), BT::InputPort<json>("array"),
      BT::InputPort<json>("null_json"), BT::InputPort<std::vector<std::string>>("strings")});
  const auto xml = tree(R"(<Sequence>
    <Checkpoint id="outputs"><Produce object="{o}" array="{a}" null_json="{n}" strings="{s}"/></Checkpoint>
    <Read object="{o}" array="{a}" null_json="{n}" strings="{s}"/>
  </Sequence>)");
  TaskSpec spec;
  for (int run = 0; run < 3; ++run) {
    auto task = engine.submitFromText(xml, spec);
    CHECK(task);
    CHECK(task.waitFor(2s) == TaskState::Succeeded);
    spec.resume_journal = task.journal();
  }
  CHECK(calls == 1);
}

void testMixedRecoveryJournal() {
  Engine engine;
  int effects = 0;
  addAction(engine, "Effect", [&](auto&, const Done&) {
    ++effects;
    return NodeStatus::SUCCESS;
  });
  addAction(engine, "Pending", [](auto&, const Done&) { return NodeStatus::RUNNING; });
  TaskSpec spec;
  spec.task_type = "order";
  const auto xml = tree(R"(<Sequence><Checkpoint id="effect"><Effect/></Checkpoint></Sequence>)");
  auto unrelated = engine.submitFromText(xml, spec);
  CHECK(unrelated && unrelated.waitFor(2s) == TaskState::Succeeded);

  auto interrupted = engine.submitFromText(tree("<Pending/>"), spec);
  CHECK(interrupted && interrupted.cancel());
  CHECK(interrupted.waitFor(2s) == TaskState::Canceled);

  spec.resume_journal = unrelated.journal();
  for (const auto& event : interrupted.journal()) spec.resume_journal.push_back(event);
  auto recovered = engine.submitFromText(xml, spec);
  CHECK(recovered && recovered.waitFor(2s) == TaskState::Succeeded);
  CHECK(effects == 2);
}

void testPackPinning(const std::filesystem::path& temp) {
  auto create = [&](const std::string& name, const std::string& version) {
    auto path = temp / (name + "-" + version);
    std::filesystem::create_directories(path / "trees");
    std::ofstream(path / "pack.json") << json{
        {"name", name}, {"version", version}, {"task_types", {{"job", {{"tree", "job"}}}}}};
    std::ofstream(path / "trees/job.xml") << tree("<AlwaysSuccess/>");
    return path.string();
  };
  Engine engine;
  engine.loadPack(create("main", "2.0.0"));
  engine.loadPack(create("other", "1.0.0"));
  TaskSpec state;
  state.task_type = "job";
  state.resume_journal = json::array({{{"event", "submitted"}, {"data", {
      {"task_type", "job"}, {"pack", "main"}, {"pack_version", "1.0.0"}}}}});
  CHECK(!engine.submitTask(state));
  state.pack_version = "2.0.0";
  CHECK(!engine.submitTask(state));
  state.pack_version.clear();
  engine.loadPack(create("main", "1.0.0"));
  auto restored = engine.submitTask(state);
  CHECK(restored && restored.waitFor(2s) == TaskState::Succeeded);
  CHECK(restored.explain()["pack"] == "main");
  CHECK(restored.explain()["pack_version"] == "1.0.0");
}

void testJournalTail(const std::filesystem::path& temp) {
  const std::string path = (temp / "journal.bin").string();
  JournalEvent event;
  event.task_id = "job";
  event.event = "submitted";
  JournalFileWriter writer;
  CHECK(writer.open(path, false));
  CHECK(writer.append(event));
  writer.close();
  {
    std::ofstream out(path, std::ios::binary | std::ios::app);
    const char partial[] = {1, 0, 0};
    out.write(partial, sizeof(partial));
  }
  json events;
  JournalFileReadStats stats;
  CHECK(readJournalFile(path, events, &stats) && stats.torn_tail);
  CHECK(writer.open(path, true, JournalFsync::PerEvent));
  event.event = "finished";
  CHECK(writer.append(event));
  writer.close();
  CHECK(readJournalFile(path, events, &stats));
  CHECK(!stats.torn_tail && events.size() == 2 && events.back()["event"] == "finished");
  {
    std::fstream damaged(path, std::ios::binary | std::ios::in | std::ios::out);
    damaged.seekg(4);
    const auto byte = damaged.get();
    damaged.seekp(4);
    damaged.put(static_cast<char>(byte ^ 1));
  }
  const auto size = std::filesystem::file_size(path);
  CHECK(!writer.open(path, true));
  CHECK(std::filesystem::file_size(path) == size);
}

void testTerminalPublication() {
  std::promise<void> entered, release;
  auto inSink = entered.get_future();
  auto gate = release.get_future();
  Engine engine;
  engine.setJournalSink([&](const JournalEvent& event) {
    if (event.event == "finished") {
      entered.set_value();
      gate.wait();
    }
  });
  auto task = engine.submitFromText(tree("<AlwaysSuccess/>"));
  CHECK(task);
  ready(inSink);
  CHECK(task.waitFor(0ms) == TaskState::Running);
  release.set_value();
  CHECK(task.waitFor(2s) == TaskState::Succeeded);
  CHECK(task.journal().back().event == "finished");
}

void testNativeWakeups() {
  Engine engine;
  auto sleeper = engine.submitFromText(tree(R"(<Sleep msec="20"/>)"));
  CHECK(sleeper && sleeper.waitFor(2s) == TaskState::Succeeded);
  auto delayed = engine.submitFromText(tree(R"(<Delay delay_msec="20"><AlwaysSuccess/></Delay>)"));
  CHECK(delayed && delayed.waitFor(2s) == TaskState::Succeeded);
  addAction(engine, "Pending", [](auto&, const Done&) { return NodeStatus::RUNNING; });
  auto timed = engine.submitFromText(tree(R"(<Timeout msec="20"><Pending/></Timeout>)"));
  CHECK(timed && timed.waitFor(2s) == TaskState::Failed);
}

int main(int argc, char** argv) {
  CHECK(argc == 2);
  const std::filesystem::path temp(argv[1]);
  std::filesystem::create_directories(temp);

  testBackpressure();
  testDeadlineAdmission();
  testActivationIdentity();
  testCheckpointTypes();
  testMixedRecoveryJournal();
  testPackPinning(temp);
  testJournalTail(temp);
  testTerminalPublication();
  testNativeWakeups();

  std::cout << "Runtime regressions passed\n";
  return 0;
}
