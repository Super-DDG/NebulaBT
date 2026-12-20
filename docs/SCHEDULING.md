# Scheduling and resource leases

Configure one engine while it has no active tasks. Each task acquires all
requests together or waits without holding a partial set. Existing
`TaskSpec::resources` entries are exclusive. They can be combined with
typed requests on distinct names.

## A reproducible capacity example

```cpp
#include <nebulabt/core/engine.hpp>
#include <iostream>
using namespace nebulabt;

int main() {
  Engine engine(std::make_shared<VirtualClock>());
  SchedulingOptions options;
  options.capacities["gpu"] = 4;
  options.max_running = 3;
  options.aging_interval_ms = 100;
  if (!engine.configureScheduling(options)) return 1;

  TaskSpec spec;
  spec.resource_policy = ResourcePolicy::Queue;
  spec.requests = {{"gpu", ResourceMode::Capacity, 3},
                   {"model", ResourceMode::Shared}};
  const auto xml = R"(<root BTCPP_format="4"><BehaviorTree ID="job">
    <WaitForSignal key="release"/>
  </BehaviorTree></root>)";
  spec.task_id = "A";
  auto a = engine.submitFromText(xml, spec);
  engine.advanceTime(0);
  spec.task_id = "B";
  auto b = engine.submitFromText(xml, spec);
  engine.advanceTime(100);
  if (!a || !b || b.state() != TaskState::Queued) return 2;
  std::cout << engine.resourceSnapshot().dump(2) << '\n';
  std::cout << b.snapshot().dump(2) << '\n';
  engine.publishSignal("release", true);
  engine.advanceTime(0);
  return a.state() == TaskState::Succeeded && b.state() == TaskState::Succeeded ? 0 : 3;
}
```

A holds three units. B waits for A and its effective priority rises by one.
The latest-value release signal also satisfies B after admission.

## Resource contract

| Request | Compatible concurrent requests |
| --- | --- |
| Exclusive | None |
| Shared | Other Shared readers |
| Capacity | Capacity requests whose combined positive units fit the configured budget |

Choose one convention per resource. Shared and exclusive requests use one
unit as a placeholder. A capacity request without a configured limit is
rejected. The engine reports used_units for Capacity owners only. Shared
readers and exclusive holders are listed in owners. Names are case sensitive.

The runtime limit max_running counts admitted tasks, including those waiting
for callbacks, performing handoff or compensating. Zero disables this quota.
EngineLimits::max_active_tasks separately bounds all accepted tasks including
waiters. A full runtime quota produces CONCURRENCY_LIMIT. It does not by itself
trigger preemption. Use Queue for work that should wait. Reject is immediate.

## Order and admission

- Priority is the default, with ascending admission order for ties. A positive
  aging_interval_ms adds one point per full interval in the current queue wait.
  It is recalculated at dispatch, without periodic wakeups. Aging alone cannot
  interrupt running work or guarantee progress when a resource never releases.
- Fifo uses admission order only. Combining it with aging is rejected.
- EarliestDeadline ranks by submission time plus deadline_ms, with undated tasks
  last. Equal deadlines use effective priority then admission order. Expiry
  does not fail work. Set timeout_ms for an actual timeout.
- priority_for is an optional user function mapping a const TaskSpec reference
  to a base integer priority. It runs once outside runtime locks on the submitting
  thread and must support concurrent callers. Throwing rejects the submission.
- Strict reserves a blocked waiter's entire requested name set against later
  queued work. WorkConserving permits bypass when actual leases allow it.
  Bypass can indefinitely delay a large request.
- Preempt requires a strictly higher base priority, a higher policy rank and
  cooperative handoff by all conflicting owners. For insufficient capacity this
  conservatively includes all contributing holders. No partial preemption is
  requested when a required owner cannot yield.

## Sequential phases

```cpp
TaskSpec spec;
spec.resource_policy = ResourcePolicy::Queue;
spec.resources = {"base"};
spec.resource_phases["pick"] = {{"arm"}, {"camera", ResourceMode::Shared}};
spec.resource_phases["idle"] = {};
```

```xml
<Sequence>
  <NavigateAndConfirmStop/>
  <ResourcePhase phase="pick"/>
  <PickAndConfirmRelease/>
  <ResourcePhase phase="idle"/>
  <NotifyCustomer/>
</Sequence>
```

The business nodes above are application registrations. A phase discards
the entire previous set, including names shared with the next set. It joins
the queue with a fresh admission order. An empty phase releases all named
resources. A phase always queues after the initial submission, including
when Reject was used initially. Phase changes emit resource_phase and
phase_started events. They are explicit safe points, not device stop commands.

Use literal phase names underneath Sequence, SequenceWithMemory or SubTree.
Validation rejects reactive or parallel ancestors and trees combining phase
changes with Compensable. A compensation might otherwise execute without the
lease needed by the original action. A preemptible spec still needs YieldPoint.
Do not carry an uninterrupted physical dependency through a phase change.
On resubmission supply the same phase definitions. Recovery replays the tree
from checkpoints and never restores a live lease.

## Operational controls

- setResourceQuarantine(name, true) gates new leases. The current owner retains
  control. Clear with false only after external verification. Quarantine is
  engine-local, in memory and independent of the physical safety controller.
- A nonempty dedup_key rejects a second active task with the same key.
  It becomes reusable at terminal publication. This is not durable idempotency.
- delay_ms defers eligibility with no claims. Use Queue or Preempt. Timeouts
  include the initial delay. A delayed task reports DELAY.
- every(period, callback) runs a short submission callback on the scheduler.
  Use a unique ID per run and a shared dedup_key to avoid overlapping work.
  Missed periods are coalesced. Invoke the returned cancellation function to
  stop future runs. Dropping the function does not cancel. In-flight callbacks
  may finish. Capture dependencies that outlive the engine and never block.
- resourceSnapshot() lists leases, capacities, quarantine and eligible waiters
  under one engine lock. Use task.snapshot() for the direct blockers of a task.
  Sample at monitoring frequency, outside tight control loops.
