# Core API reference

[Handbook](../README.md) · [简体中文](../../zh-CN/reference/api.md)

[Engine](../../../include/nebulabt/core/engine.hpp) · [TaskSpec / TaskHandle](../../../include/nebulabt/core/task.hpp) · [NebulaAction](../../../include/nebulabt/sdk/action.hpp) · [EnginePool](../../../include/nebulabt/core/engine_pool.hpp) · [TaskGroup](../../../include/nebulabt/core/task_group.hpp)

Common calls in lifecycle order. See the public headers above for complete signatures and overloads. The default scheduler runs start and halt. Never block it waiting for a task.

## Engine

| API | Contract |
| --- | --- |
| `registerAction(tag, action)` | Register shared actions before building trees. Isolate state across overlapping activations. |
| `submitFromText(xml, spec)` / `submitFromFile(path, spec)` | Return a TaskHandle. Check validity first. Relative files resolve from the process working directory. |
| `prepareTemplate(name, xml)` / `submitTemplate(name, spec)` | Preparation throws on failure and preserves the prior definition. Each submission gets a tree and blackboard. |
| `loadPack` / `submitTask` | Register actions, load a directory with pack.json, then select work by task_type. |
| `submitGroup(group)` | Returns TaskGroupHandle. Check validity before join. results follows declaration order. |
| `setLimits` / `configureScheduling` | Set limits before work. Configure scheduling while idle and check the boolean result. |
| `resourceSnapshot()` | Observe owners, waiters and capacity. A snapshot confers no access rights. |
| `setExternalLoop()` / `poll()` | Select before submission. poll returns a work count. Drive, advance time and destroy on the same host thread. |
| `publishSignal(name, value)` | Thread-safe, returns bool. Updates can coalesce. |
| `setState` / `getState` | Timestamped values with TTL. Missing or expired values yield an empty optional. |
| `subscribe` / `readEvent` | New cursors start at the tail. One caller advances each mutable cursor. |
| `publishEvent` / `acknowledge` | Return bool. Inspect eventStats before retrying rejected records. |
| `setJournalSink` / `setDurableJournalSink` | Observers receive events. Durable sinks return true only after satisfying the storage contract. |
| `enableStudio(port)` / `disableStudio()` | Serialize on the host thread. Default 8765. Returns a private URL and throws on bind conflict. |

## TaskSpec · TaskHandle · NebulaAction

| Member | Meaning |
| --- | --- |
| `task_id` / `task_type` / `params` | Active IDs must be unique, blank IDs are generated. Type selects work and parameters seed the blackboard. |
| `resources` / `requests` / `resource_policy` | Exclusive names or typed requests. Reject by default, Queue or Preempt by choice. |
| `priority` / `deadline_ms` / `timeout_ms` | Higher priority wins by default. Deadline affects ordering. Timeout bounds work, zero disables it. |
| `state()` / `wait()` / `waitFor(duration)` | Return TaskState. wait blocks until terminal. waitFor can still return Running. |
| `pause()` / `resume()` / `cancel()` | Report acceptance. Pause requires a preemptible task and YieldPoint. Resume returns a manually paused task to the queue. |
| `error()` / `failures()` | Use error for rejected submissions and failures for accepted tasks. |
| `snapshot()` / `explain(true)` / `journal()` | Inspect current blockers, report with blackboard and event sequence. Redact before sharing. |
| `providedPorts()` / `start(ctx, done)` | Declare ports. Return SUCCESS, FAILURE or RUNNING. Only the first completion per activation counts. |
| `ctx.in<T>` / `ctx.out` / `ctx.fail` | Read and write typed ports during activation. Record application codes and reasons on failure. |
| `ctx.scheduleTimer` / `halt(ctx)` | One pending timer per activation. Request external cancellation in halt without blocking the scheduler. |

## Common lifecycle paths

```mermaid
stateDiagram-v2
  Queued --> Running
  Running --> Queued: ResourcePhase
  Running --> Pausing
  Pausing --> Paused
  Paused --> Running
  Running --> Succeeded
  Running --> Stopping
  Stopping --> Compensating
  Compensating --> Failed
  Running --> Failed
  Running --> Canceled
```

Succeeded, Failed and Canceled are terminal. The diagram shows common paths. Any nonterminal state can fail or be canceled. [TaskState](../../architecture/LIFECYCLE.md) · [EngineLimits](../../architecture/SCHEDULER.md) · [EventCursor](../../architecture/EVENTS.md) · [GroupRecovery](../../architecture/GROUP_RECOVERY.md)

---

← [Choose a concurrency model](../guides/choose.md) · [XML nodes and ports](nodes.md) →
