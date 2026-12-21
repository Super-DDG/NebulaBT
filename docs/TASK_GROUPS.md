# Task groups and DAG workflows

Each vertex is a complete XML behavior tree. Independent roots can overlap.
The engine still ticks trees serially. Use isolated executors for blocking work.

```cpp
#include <nebulabt/core/engine.hpp>

int main() {
  nebulabt::Engine engine;
  const auto xml = R"(<root BTCPP_format="4"><BehaviorTree ID="step"><AlwaysSuccess/></BehaviorTree></root>)";
  nebulabt::TaskGroup group;
  group.max_parallel = 2;
  group.tasks = {{"inventory", xml}, {"payment", xml},
                 {"dispatch", xml, {"inventory", "payment"}}};
  auto run = engine.submitGroup(std::move(group));
  if (!run) return 1;
  return run.join() == nebulabt::TaskState::Succeeded ? 0 : 2;
}
```

Replace the sample trees with application XML. GroupTask fields are name,
XML, predecessor names and optional TaskSpec. Names are local to one group.
Explicit task IDs must also be unique among active engine tasks. Edges
require success from every predecessor. They do not copy blackboard data.
Use explicit task IDs and TaskSpec::inherit_blackboard_from for one retained
source, or pass application data through your own store.

## Admission and results

- Empty groups, duplicate names or IDs, unknown or repeated dependencies,
  cycles and tree validation errors return an invalid handle with error().
  Runtime admission can still fail, for example on a resource conflict.
  An accepted group does not reserve future capacity or roll back side effects.
- max_parallel limits admitted children, including resource waits. Zero allows
  all ready children. Engine limits still apply. Child timeouts begin on
  admission. Use Queue when competing children should wait for a device.
- FailFast skips pending work and requests cancellation of admitted siblings.
  ContinueIndependent skips descendants of unsuccessful tasks and runs the
  remaining branches. A rejected, failed or individually canceled child
  makes the group fail. Explicit group cancellation produces Canceled.
- results() returns a copy in declaration order. Inspect status and reason,
  then use task.snapshot(), task.failures() or task.explain(true) when a
  child has a handle. Active includes resource queues and cleanup.
- cancel() is cooperative. join() waits for all admitted tasks to reach a
  terminal state, including compensation. It does not wait for application
  callbacks or guarantee external work has stopped. waitFor returns the
  current state on timeout without canceling. Dropping a handle leaves work
  running. Drive external loops with poll() before checking completion.
- Graphs are static and in memory. The group itself is absent from activeTasks().
  Recovery of an entire graph across restarts is outside this release.
