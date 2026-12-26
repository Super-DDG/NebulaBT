# NebulaBT runtime architecture

NebulaBT runs multiple tasks inside one process. Applications own device drivers,
service clients and game objects. The public boundary is the installed
`nebulabt::nebulabt` CMake target and headers under `include/nebulabt`.
Internal headers under `src/core` are private. The units below share an
EngineCore instance and do not introduce additional workers or public libraries.

## Runtime map

[中文架构图](docs/architecture/DESIGN.md) · [Tutorial](docs/tutorials/en/README.md)

```mermaid
flowchart TD
  app["Host application"] -->|XML + TaskSpec| api["Engine"]
  subgraph core["EngineCore"]
    check["Validate tree and ports"] --> queue["Resource arbitration"]
    queue -->|Admit| drive["Scheduler"]
    drive -->|Tick| tree["BehaviorTree.CPP"]
    tree --> bridge["Action bridge"]
    drive --> state["Lifecycle and snapshots"]
    state --> journal["Optional journal"]
  end
  api --> check
  bridge --> io["Application actions"]
  io -->|Done| drive
  state --> handle["Task handle"]
  state --> live["Live session"]
  live -->|HTTP| studio["Studio"]
  replay["Offline recording"] --> studio
```

Read the left loop as one activation. A pending action yields control so other tasks can progress. A completion queues work for the scheduler. The host can drive the same scheduler with poll(). The right side shows observation paths. A saved recording can be opened independently of the running engine.

## Follow one task

| Step | Source under src/core | Responsibility |
| --- | --- | --- |
| Submit | engine.cpp, pack_router.cpp | Resolve a pinned, active or canary pack and construct the tree |
| Validate | tree_check.cpp, schema.cpp | Check data flow, schema and handoff placement |
| Admit | resource_queue.cpp, resource_policy.cpp | Rank eligible waiters, arbitrate whole resource sets and transfer phase leases |
| Offload | executor.cpp | Bound worker admission and return a single activation result through Done |
| Execute | scheduler.cpp, engine_core.cpp | Dispatch jobs, tick the tree, handle timers and publish terminal state |
| Interact | bridge_node.cpp, signals.cpp | Bridge async actions and wake waiters on latest-value changes |
| Persist | journal_host.cpp, journal_file.cpp | Sequence events, acknowledge durable writes and restore checkpoints |
| Unwind | compensation.cpp | Run armed steps in reverse order on the failure path |
| Lifecycle | lifecycle.cpp | Validate each edge, account for elapsed time and snapshot direct blockers |
| Inspect | task.cpp, node_stats.cpp | Expose task handles, results and diagnostic snapshots |

## Concurrency contracts

- One scheduler drives a given engine. In external-loop mode the host drives it via
  poll(). Avoid blocking either path. A watchdog running on that scheduler cannot
  interrupt a blocked callback.
- Tree construction uses create_mu because the factory shares parser state.
  EngineCore::mu protects registries and reservations. Copy observer functions while
  locked and call them after releasing the lock. Keep journal history under journal_mu.
- Read a live tree on the scheduler thread. Use TaskHandle::explain() from clients.
  An async completion may arrive after cancellation. Return results through Done
  and avoid retaining references to tree-owned state across callbacks.
- A queued reservation can block another waiter even when the device is idle.
  A cooperative YieldPoint must permit transfer of every held resource.
  Software task cancellation alone cannot establish physical device safety.

## Recovery boundaries

A durable action records intent before issuing an external request. After a crash,
an intent without a committed result requires reconciliation using the original
operation key. A checkpoint cannot make an arbitrary external call atomic.
The latest value of a signal can predate the current operation. Correlate replies
in the adapter. In-process pause state does not survive a restart.

## 维护指引

从提交入口追踪任务时，先检查树包版本和校验结果，再检查资源预约、调度和节点回调。
修改暂停或取消时同时检查补偿和终态发布。修改恢复路径时同时运行设备恢复、随机恢复
和进程崩溃测试。M01 保留 EngineCore 的状态所有权，后续模块拆分以可独立验证的行为边界为准。

See [usage](docs/zh-CN/README.md), [design history](docs/architecture/README.md) and
[engineering decisions](docs/architecture/adr/ADR-004-runtime-boundaries.md).

## Events and state

[ADR-007](docs/architecture/adr/ADR-007-events.md) defines the engine-local retention boundary.
The implementation in src/core/events.cpp serializes stream updates, cursor reads
and wait registration under EngineCore::mu. A coalesced scheduler job snapshots
waiting tasks and requests ticks outside the lock. Blackboard output and journal
writes likewise occur after unlocking. Each wake may revisit all event waiters.

## Task groups

[ADR-008](docs/architecture/adr/ADR-008-task-groups.md) describes graph validation and
scheduler ownership. A group holds no resource lease. Every admitted child
passes through the same admission and cleanup path as an individual tree.

## Group durability

[ADR-009](docs/architecture/adr/ADR-009-group-recovery.md) defines the child admission
boundary. GroupPersistence validates workflow identity and tracks attempts.
GroupSession owns exclusive storage access. GroupRun persists each outcome
before a dependent can start. Single-tree journals retain their existing API.

## Studio

[ADR-010](docs/architecture/adr/ADR-010-studio.md) describes the sampling boundary.
The runtime exposes versioned JSON. Only the CLI embeds the HTML application.
The browser has no engine control channel.

## Live Studio

[ADR-011](docs/architecture/adr/ADR-011-live-studio.md) separates observation from transport.
The engine emits one selected frame on a host-owned stream. A separate process
pushes updates to a local browser using Server-Sent Events.

### Embedded Linux transport

Engine owns one optional read-only loopback HTTP/SSE worker. Startup binds
synchronously. Shutdown joins the worker before scheduler drain. A random
session path gates the page and stream. No task commands are accepted.
Up to eight connections share one recorder. Only writable viewers with no
pending sample receive the next frame, at most once per 100 ms. Requests
are limited to 8 KiB and published frames to 1 MiB. Slow writes expire after
five seconds. Without viewers there is no capture. Reconnection resumes with
the next sample. The Python bridge remains available for buffered replay.

## Adapter registration (M09.1)

The host links trusted adapters and injects their clients and executors.
Engine stages actions and port descriptions outside the creation mutex.
Under that mutex it checks instance and factory names, publishes the batch
through BridgeNode and records the Studio action tags. Registration failures
remove the batch before releasing the mutex. Plugin callbacks can run even
when a competing installation wins, so keep binding free of external effects.
See [adapter lifetime and examples](docs/integration/ADAPTERS.md).
