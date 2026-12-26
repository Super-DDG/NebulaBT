# Lifecycle diagnostics

Use `engine.activeTasks()` to enumerate handles ordered by task ID. The membership
is captured once. A task can finish before you read its handle. Each
`task.snapshot()` reads one lifecycle and the resource queue under the engine
mutex, then formats JSON outside the lock. It does not enqueue a scheduler job.
A rejected or empty handle returns JSON null. Use `task.error()` for a rejection.

## Walk a queue

In [the regression test](../../tests/test_lifecycle.cpp), A holds the base, B waits
for both the base and the camera, C wants the camera, and X needs only audio.
X completes independently. A subset of C's snapshot is shown below.

```json
{
  "task_id": "C",
  "state": "QUEUED",
  "wait_reason": "RESOURCES",
  "blocked_by": ["B"],
  "waiting_for": [
    {"resource": "camera", "blocked_by": "B", "reason": "RESOURCE_RESERVED"}
  ]
}
```

B's snapshot points to A with RESOURCE_HELD. Each resource reports the first
eligible prior claimant under strict reservation, otherwise its conflicting owners. An indirect dependency can change
between reads. Bound traversal and track visited IDs. A task ID can be reused
after completion. Hold the original handle to track one execution.

## Fields

| Field | Contract |
| --- | --- |
| source, recovered | TEXT, FILE or PACK, plus whether a resume journal was supplied |
| elapsed_ms | Time since submission on the engine clock, frozen at terminal publication |
| state_ms | Time in the current open interval, zero for terminal states |
| durations_ms | Cumulative time by nonterminal state, including the open interval |
| requested_by | Original handoff initiator during PAUSING or PAUSED |
| waiting_signals | Sorted distinct registered signal keys, without values |
| wait_reason | NONE, DELAY, CANCEL_PENDING, MANUAL_RESUME, RESOURCES, DISPATCH, HANDOFF, COMPENSATION or SIGNAL |
| reason | Description of the latest lifecycle edge |
| outcome_code | Empty until terminal, then SUCCESS, TREE_FAILURE, EXCEPTION, CANCEL_REQUESTED, ENGINE_SHUTDOWN, TASK_TIMEOUT or TASK_WATCHDOG |

RUNNING includes asynchronous waits. Timings measure elapsed time, not CPU.
PAUSED includes time waiting to reacquire a lease. An active signal wait may
coexist with other branches. NONE means there is no classified runtime wait.
Use explain() for tree position and individual failure codes. Its tree is
sampled separately and can be newer than the lifecycle fields.

## Observe transitions

```cpp
engine.onStateChanged([](const nebulabt::TaskTransition& edge) {
  std::cout << edge.task_id << " " << nebulabt::toString(edge.from)
            << " -> " << nebulabt::toString(edge.to) << "\n";
});
```

QUEUED is the initial state. Observers receive subsequent edges, including
terminal transitions. The single observer runs synchronously on the scheduler
after state publication and lock release. It may inspect snapshots. Avoid
blocking, calling wait(), advancing the clock or destroying the engine here.
Exceptions are logged. Replace the observer with `engine.onStateChanged({})`
to unsubscribe. An already captured callback may still run. Captured objects
must survive shutdown or use weak references. Waiting for a terminal task
does not guarantee the observer has returned.

## Transition rules

All nonterminal states may fail or be canceled, including during shutdown.
The table lists all other allowed destinations.

| From | Other destinations |
| --- | --- |
| QUEUED | RUNNING |
| RUNNING | QUEUED (phase change), PAUSING, STOPPING, COMPENSATING, SUCCEEDED |
| PAUSING | PAUSED, STOPPING, COMPENSATING, SUCCEEDED |
| PAUSED | RUNNING, STOPPING, COMPENSATING |
| STOPPING | COMPENSATING |
| COMPENSATING | None |

Terminal states have no outgoing transitions. Invalid internal edges raise
a logic error. Public pause, resume and cancel continue to use their existing
acceptance rules.
