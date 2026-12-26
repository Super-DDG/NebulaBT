# Durable task groups

Create a unique workflow ID and a private path per business operation.
Run this example once without arguments, then with the argument resume.
The second invocation returns two restored results without running either tree.

```cpp
#include <nebulabt/core/engine.hpp>
#include <iostream>

int main(int argc, char**) {
  using namespace nebulabt;
  Engine engine;
  const auto xml = R"(<root BTCPP_format="4"><BehaviorTree ID="step"><AlwaysSuccess/></BehaviorTree></root>)";
  TaskGroup plan{{{"pick", xml}, {"ship", xml, {"pick"}}}};
  GroupRecovery options{fileGroupStore("order-42.snapshot"), "order-42-v1"};
  if (argc > 1) options.mode = RecoveryMode::Resume;
  auto run = engine.submitGroup(plan, options);
  if (!run) {
    std::cerr << run.error() << '\n';
    return 1;
  }
  if (run.join() != TaskState::Succeeded) {
    std::cerr << run.persistenceError() << '\n';
    return 2;
  }
  for (const auto& child : run.results())
    std::cout << child.name << " restored=" << child.restored << '\n';
}
```

## Restart protocol

1. Re-register actions and submit the same plan, ID, path and implementation
   version with RecoveryMode::Resume. XML, dependency order, TaskSpec and
   policy must match. Version action semantics in the ID. Create refuses
   existing records. Resume refuses missing or damaged records. A rejected
   scheduler post can leave a prepared snapshot, so inspect before retrying.
2. Set options.reconcile to a read-only function taking const UncertainChild&.
   Query the authoritative service by group_id, name and stable task_id.
   The attempt counter starts at one. Use NebulaCtx::taskId() with a distinct
   operation suffix per effect as a downstream idempotency key. Duplicate
   suppression must be implemented by the receiving service.
3. Return Resolution::Succeeded only for a fully completed child, Failed for
   confirmed failure, or Retry when restarting the whole child is safe.
   Retry increments attempt and reuses task_id. A canceled workflow cannot
   retry. Unknown or no callback rejects submission with UNKNOWN_OUTCOME.
   No decisions are committed until every uncertain child is resolved.
4. Check the handle, join on the host and inspect results(). Restored outcomes
   have restored=true and no live task handle. On storage failure inspect
   persistenceError() and reload durable state before deciding what to do.

## Scope and operating limits

- Default groups remain in memory. This opt-in protocol records DAG outcomes,
  cancellation and attempts. It does not capture running stacks, event queues,
  live blackboards, outputs, timers or remote effects. A retry starts a fresh
  tree with the submitted spec. Use the existing single-tree journal and
  checkpoint APIs for finer boundaries. Volatile blackboard inheritance is
  rejected. Keep downstream inputs in a durable application store.
- Create and resume both require an exclusive session. Use one trusted local
  POSIX filesystem supporting flock, atomic rename and directory fsync. Keep
  the .lock sidecar in place. A crash can leave unused .tmp files. Protect
  the directory because definitions contain XML, parameters and journal data.
  The existing 64 MiB journal frame limit applies to each snapshot.
- GroupStore::open returns an exclusive GroupSession. load returns nullopt only
  for absence. save must durably and atomically replace the snapshot or throw.
  Keep storage callbacks bounded and non-reentrant. Full synchronous snapshots
  can delay unrelated tasks on the same scheduler. No distributed fencing or
  exactly-once external execution is provided.
