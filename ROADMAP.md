# NebulaBT development roadmap / 开发路线

The M01–M12 series starts at 1.9. Earlier M1–M11 labels in the design history
describe prior releases. Version targets below are proposals, not shipped APIs.
The current candidate is 1.18.1-rc.1. CMake uses the numeric version 1.18.1.

| ID | Target | Scope / 范围 | Acceptance / 验收 |
| --- | --- | --- | --- |
| M01 | 1.9 | Engineering foundation 工程治理 | Clean default build, CTest and installed consumer |
| M02 | 1.10 | Lifecycle 任务诊断 | Explain every queue wait, including indirect reservations |
| M03 | 1.11 | Executors 执行隔离 | A blocked isolated action does not stall unrelated tasks |
| M04 | 1.12 | Scheduling 资源调度 | No duplicate ownership during cancellation and handoff |
| M05 | 1.13 | Events 事件语义 | A stale acknowledgement cannot complete a new operation |
| M06 | 1.14 | Composition 任务组合 | Detect cycles and verify child cancellation and joining |
| M07 | 1.15 | Recovery 恢复 | Inject crashes at durable boundaries and surface unknown outcomes |
| M08 | 1.16 | Diagnostics 观测 | Trace a wait from task to resource to owner |
| M08.1 | 1.16.1 | Live Studio 实时诊断 | Reconnect and compare allowlisted blackboard values |
| M08.1.1 | 1.16.2 | Embedded Studio | Start read-only monitoring from Engine on default port 8765 |
| M08.1.2 | 1.16.3 | Standalone Studio | Connect from a separate workstation |
| M08.1.3 | Studio | Device connections | Connect to an SSH alias or user@host without a manual tunnel |
| M08.2 | Studio | Visual tree canvas | Pan, zoom, arrange, reparent and round-trip XML with undo and redo |
| M08.3 | Studio | Visual debugger | Step and rewind mock execution, pause playback on task-scoped observations |
| M08.4 | Studio | Project workspace | Round-trip multi-file layouts and run an exported dependency graph in a C++ host |
| M08.5 | 1.16.4 | Studio diagnostics | Explain sampled contention, compare node counters and discover opt-in action models |
| M09 | 1.17 | Adapters 领域适配 | Run robot, service and game examples without hardware |
| M09.1 | 1.17.0 | Adapter SDK | Install named plugin instances atomically and use them from XML and Studio |
| M09.2 | 1.17.1 | ROS 2 services and publishers | Verify a Jazzy service → blackboard → topic loopback and isolated cancellation |
| M09.3 | 1.17.2 | Cloud services | Deliver an HTTP receipt to MQTT with bounded retries, POST keys and cancellation |
| M09.4 | 1.17.3 | Game loop | Bound frame dispatch, scale game time and run 1,000 NPC trees at three cadences |
| M09.5 | 1.17.4 | Embedded Linux | Inject GPIO, UART and classic CAN drivers and run AArch64 binaries under QEMU |
| M09.6 | 1.17.5 | Plugin tooling | Generate a C++ plugin, check a dependency graph and round-trip its catalog in Studio |
| M10 | 1.18 | Footprint 平台裁剪 | Publish measured memory and latency by build profile |
| M10.1 | 1.18.0 | Core / Lite / Full builds | Verify installed components, telemetry, embedded UI and device binary size per profile |
| M10.2 | 1.18.1 | Runtime memory | Compare 1–10,000 active tasks and release phases across all profiles, isolate XML documents and trim retained snapshots immediately |
| M10.3 | 1.18.2 | Prepared task templates | Reuse parsed XML, isolate instances and track submission, first action and completion latency |
| M10.4 | 1.18.3 | Scheduler throughput | Batch admission, queue metrics, timer isolation and four-producer stress tests |
| M10.5 | 1.18.4 | Engine pool | Optional parallel task execution, worker affinity, isolated factories and scaling benchmarks |
| M10.6 | 1.18.5 | Pool coordination | Global admission and controls, resource ownership, broadcasts, snapshot transfer and per-worker Studio sessions |
| M10.7 | 1.18.6 | Pool stability and performance | Shard the ID index, verify bounded admission and drain races, compare release binaries on one host |
| M10.8 | 1.18.7 | Release preparation | Bilingual entry points, illustrated walkthrough, executable examples and single-worker routing |
| M11 | 2.0 | Compatibility 稳定发布 | Validate migrations against maintained 1.x consumers |
| M12 | 2.x | Distributed execution 远程执行 | Test worker loss, duplicate messages and stale leases |

## M01 release checklist

1. Record baseline 863d159 and run all 15 CTest cases.
2. Review public declarations and [runtime boundaries](ARCHITECTURE.md).
3. Verify fresh configuration without ZeroMQ and explicit Groot2 builds in CI.
4. Verify presets, static checks, installed consumer and a clean source tree.
5. Review ARM64, sanitizers and compiler matrix results before publishing a tag.

## M02 regression covered by tests/test_lifecycle.cpp

A owns base. B requests base and camera at priority 5. C requests camera at
priority 1. X requests audio. X should complete. Explain that B waits on A
and C waits on B's reservation. After A releases, B and C should finish in
order. Keep these diagnostics separate from future changes to fairness policy.

## M03 regression covered by tests/test_executor.cpp

Hold one worker behind a gate and fill its queue. Verify that unrelated trees
finish, excess work fails immediately and canceled queue entries skip user
code. Advance virtual time across a deadline, reuse a task ID and release
the late worker. See [execution contracts](docs/architecture/EXECUTORS.md).

## M05 regression covered by tests/test_events.cpp

Issue the same command twice. Deliver the old reply and a notification carrying
the new ID. Only a typed acknowledgement for the new command may finish the wait.
Also cover early replies, discarded history, independent readers and TTL expiry.

## M06 regression covered by tests/test_task_group.cpp

Reject a disconnected cycle before admitting even a valid root. Join a diamond
only after both branches succeed. Cancel running and resource-queued children
and verify the group reaches its terminal state after both children do.

## M07 regression covered by tests/test_group_recovery.cpp

Kill a process after durable intent, after an external effect and after the
completion record. Verify no automatic replay of uncertain work. Kill with
two outstanding intents and require both decisions before dispatch. Exercise
write failures, lock contention, cancellation, plan drift and torn snapshots.

## M08 regression covered by tests/test_studio.cpp and tests/studio_browser.py

Follow Inspect through a camera reservation to Pick, then through the arm
lease to Calibrate and its signal. Jump from the Dispatch timeout to the
preceding acknowledgement wait. Export an edited XML tree and validate it.

## M08.1 regression covered by tests/test_studio.cpp and tests/studio_live.py

Observe an actual running tree, freeze the view while sampling continues, compare
values and resume. Exercise a closed SSE response, cursor replay, overflow and
redacted exports. Bound the number of outstanding timed-out inspection jobs.
