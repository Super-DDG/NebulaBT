<p align="center"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/nebulabt-dark.svg"><img src="docs/images/nebulabt.svg" width="112" alt="NebulaBT logo"></picture></p>

# NebulaBT

### Orchestrate complex tasks. Keep your code simple.

**NebulaBT is a modern C++17 task orchestration and scheduling framework built on behavior trees, designed for complex workflows, concurrent tasks, and shared resource coordination.**

It decouples business logic, workflow definitions, and scheduling policies, enabling developers to compose complex tasks declaratively while managing execution, coordination, and recovery through a unified runtime.

With event-driven execution, priority scheduling, resource arbitration, task dependencies, checkpoint recovery, and visual diagnostics, NebulaBT helps developers build reliable, scalable, and maintainable systems.

Designed for **robotics, industrial automation, embedded systems, automated testing, cloud services, game AI, and embodied intelligence.**

| 🌳 Orchestration | ⚡ Scheduling | 🔄 Recovery | 🔍 Observability |
|:---:|:---:|:---:|:---:|
| Declarative behavior trees | Concurrent tasks | Timeouts and retries | Live monitoring |
| Reusable actions | Priority and cooperative preemption | Checkpoint recovery | Execution replay |
| Task dependencies and DAGs | Resource arbitration | Failure compensation | Visual diagnostics |

**You define the business logic. NebulaBT coordinates execution.**

[简体中文](README.zh-CN.md) · [Quick start](#quickstart) · [Tutorial](docs/en/getting-started/README.md) · [Examples](examples/README.md) · [Developer handbook](docs/en/README.md) · [Documentation](docs/README.md) · [Architecture](ARCHITECTURE.md)

[![CI](https://github.com/Super-DDG/NebulaBT/actions/workflows/ci.yml/badge.svg)](https://github.com/Super-DDG/NebulaBT/actions/workflows/ci.yml) [![Apache 2.0](https://img.shields.io/badge/license-Apache%202.0-2563eb)](LICENSE)

## Why NebulaBT?

**The camera works. Why is inspection stuck?** Inspect needs the camera held by Pick. Pick needs the arm held by Calibrate. Calibrate is waiting for a signal. The clue you need is `arm.ready`, three steps away from the task that looks stuck.

As workflows grow, each callback can end up deciding what runs next, who owns a device, how long to wait and how to recover. NebulaBT gives each decision a place.

| Problem | How to handle it |
| --- | --- |
| Changing retry order touches several callbacks | Compose sequences, fallbacks and retries in reusable [tree templates](docs/architecture/TEMPLATES.md). |
| Waiting for a sensor stalls unrelated tasks | Return RUNNING and wake tasks with [events](docs/architecture/EVENTS.md), or move blocking calls to an [executor](docs/architecture/EXECUTORS.md). |
| Delivery and charging both need the drive base | Declare exclusive access and priority. [Yield cooperatively](docs/architecture/SCHEDULING.md) at a safe handoff point. |
| Some stations can run in parallel while others depend on earlier results | Express dependencies with [task groups](docs/architecture/TASK_GROUPS.md). Use an [engine pool](docs/architecture/ENGINE_POOL.md) for independent scheduler threads. |
| A step fails or the process restarts | Define compensating actions and recover from committed [checkpoints](docs/architecture/GROUP_RECOVERY.md). Reconcile or deduplicate external effects such as charges and device commands. |

## Trace a blocker in Studio

![18-second tour of a live connection, recorded blockers, resource owners, failure analysis and the tree editor](docs/images/studio-tour.gif)

The first two frames show a local engine connection. The tour then switches to a recorded order. At **420 ms**, trace Inspect back to Calibrate. Jump to failure to investigate a separate Dispatch timeout.

[Connect locally or remotely](docs/en/studio/README.md) · [Edit trees](docs/en/studio/editor.md) · [Debug offline](docs/en/studio/debug.md) · [Replay a failure](docs/en/studio/replay.md)

<details>
<summary>Open full-resolution screenshots</summary>

[Wait chain](docs/images/studio.png) · [Failure frame](docs/images/failure.png) · [Editor](docs/images/editor.png)

</details>

<a id="quickstart"></a>

## Run your first task

Run an inspection without hardware on Linux with Git, Make, CMake 3.16+ and a C++17 compiler. BehaviorTree.CPP is vendored.

```bash
git clone https://github.com/Super-DDG/NebulaBT.git
cd NebulaBT
cmake --preset release
cmake --build --preset release --target inspection -j 4
./build/release/inspection
```

Expect `first: TASK_TIMEOUT`, then `second: SUCCESS` and exit code 0. The [example](examples/inspection.cpp) advances a virtual clock to a 50 ms deadline, then runs again with a timely sensor reply.

![Two executions of the same inspection tree](docs/images/inspection.svg)

<details>
<summary>Reproduce the Studio recording</summary>

```bash
cmake --build --preset release --target nebula -j 4
./build/release/tools/nebula studio build/release/demo.html
```

Open `build/release/demo.html`. The Dispatch timeout is intentional.

</details>

## From one submission to three tasks

**1 · Wait for a sensor.** This complete SDK example allows one second. An invalid handle means submission failed. Remove publishSignal to trigger a timeout and exit code 2.

```cpp
#include <nebulabt/core/engine.hpp>
#include <iostream>

int main() {
  nebulabt::Engine engine;
  nebulabt::TaskSpec spec;
  spec.timeout_ms = 1000;
  auto task = engine.submitFromText(R"(
    <root BTCPP_format="4"><BehaviorTree ID="Inspect">
      <WaitForSignal key="part.ready" equals="true"/>
    </BehaviorTree></root>)", spec);
  if (!task) {
    std::cerr << task.error() << '\n';
    return 1;
  }
  engine.publishSignal("part.ready", true);
  return task.wait() == nebulabt::TaskState::Succeeded ? 0 : 2;
}
```

**2 · Declare access to a shared device.** The next two excerpts come from the [camera queue](examples/learning/queue.cpp). Each job requests exclusive camera access and queues on conflict.

```cpp
TaskSpec spec;
spec.task_id = id;
spec.resources = {"camera"};
spec.resource_policy = ResourcePolicy::Queue;
spec.priority = priority;
```

**3 · Coordinate three tasks.** The example's submit helper assigns a distinct release signal per job. Here the host drives the scheduler with poll.

```cpp
auto a = submit("A", 0);
engine.poll();
auto b = submit("B", 1);
auto c = submit("C", 10);
engine.poll();
```

Expect `camera: A -> C -> B`. A gets the camera first. C outranks B in the queue but cannot interrupt A. For cooperative handoff, see [delivery and charging](docs/en/tutorials/scheduling.md).

<details>
<summary>Install the SDK and run the camera queue</summary>

Run from the repository root. If examples/learning is missing, switch to `feature/m11-p0-docs` first.

```bash
cmake --build --preset release -j 4
cmake --install build/release --prefix "$PWD/build/sdk"
cmake -S examples/learning -B build/learning -DCMAKE_PREFIX_PATH="$PWD/build/sdk"
cmake --build build/learning --target queue -j 4
./build/learning/queue
```

</details>

<details>
<summary>From callbacks to a behavior tree</summary>

In a hand-written asynchronous state machine, the payment callback tracks attempts, sets a retry timer, checks a time budget and decides when to switch providers. Here is the payment branch from the [order fulfillment example](examples/order_fulfillment/main.cpp).

```xml
<Fallback name="payment">
  <RetryWithDelay attempts="3" delay_ms="30" budget_ms="2000">
    <ChargePayment provider="primary"/>
  </RetryWithDelay>
  <ChargePayment provider="backup"/>
</Fallback>
```

The primary provider gets **up to three attempts**, 30 ms apart, with a two-second retry budget. Fallback calls the backup if the primary branch fails. Edit the policy in XML while keeping the provider integration in C++. The full example uses mocks to verify normal payment, failover and inventory release after shipping fails.

</details>

## Choose a starting point

**Who gets the device next? How long should a task wait? What happens after a failure?** Start with the closest scenario below. These examples use simulated hardware or local data. [Run the examples](examples/README.md) · [Build the lessons](docs/en/getting-started/README.md)

| Scenario | Engineering question | What to observe |
| --- | --- | --- |
| Mobile robots and AGVs | Can charging take the drive base during delivery? | [Delivery scenario F](examples/robot_delivery/main.cpp) waits for a stop acknowledgement, resumes navigation after charging and picks up the item once. |
| Industrial inspection | Can an urgent job go first when three jobs share a camera? | [Camera queue](examples/learning/queue.cpp) prints `camera: A -> C -> B`. C outranks B but waits for A to release the camera. |
| Warehousing and packing | How does a part ID cross worker boundaries? | [Station handoff](examples/shift_handoff.cpp) transfers P42 from a snapshot on camera[1] to packer[0]. |
| Automated testing | How can a test reproduce a missing sensor reply reliably? | [Inspection](examples/inspection.cpp) advances a virtual clock by 50 ms. The first run times out. The second receives a signal and succeeds. |
| Embedded Linux | How can a host loop coordinate several interfaces? | [Simulated board](examples/embedded_board.cpp) drives an LED from GPIO input and forwards UART data to CAN. |
| Cloud order fulfillment | What if the primary payment provider is down or shipping fails after reservation? | [Order fulfillment](examples/order_fulfillment/main.cpp) verifies payment failover and inventory release in separate scenarios. |
| Game AI | How does a guard interrupt patrol when a player approaches? | [Guard NPC](examples/game_npc/main.cpp) reacts to changing conditions. See [frame budgets](docs/integration/GAME_LOOP.md) for game loop integration. |
| AI-assisted decisions | What if conditions change after a model chooses to engage? | [Mock model scenario E](examples/game_npc/main.cpp) uses ReactiveGuard to halt the action when the condition becomes false. |

**Connect your system**　[ROS 2 services and topics](docs/integration/ROS2.md) · [Board I/O](docs/integration/EMBEDDED.md) · [HTTP requests and MQTT notifications](docs/integration/CLOUD.md). Each integration has its own dependencies and test setup.

<details>
<summary>How could these examples fit together on a factory test line?</summary>

Consider a design where power and communication checks can run independently but stations share a test instrument.

1. Express prerequisites with a [TaskGroup](examples/learning/workflow.cpp). Write factory settings only after both checks succeed.
2. Request the same exclusive resource for each step using the instrument, as in the [camera queue](examples/learning/queue.cpp). Correlate replies per check so a delayed response cannot satisfy the next unit.
3. On a communication timeout, record the failure and reconcile device state before retesting. Use [Studio](docs/en/studio/replay.md) to distinguish waiting for a lease from waiting for a reply.

A deployment still needs instrument drivers, report storage and hardware interlocks.

</details>

## When should you use NebulaBT?

| What you need | Where to start |
| --- | --- |
| A few synchronous steps and simple state transitions | Keep ordinary functions or an existing state machine. |
| Independent blocking calls in parallel | Use a bounded thread pool with explicit cancellation and timeouts. |
| Control flow and nodes inside one tree | Use BehaviorTree.CPP directly. |
| Tasks competing for resources with queues, handoffs, diagnostics and recovery | Use NebulaBT to coordinate tasks around existing actions. |

NebulaBT runs in your process. Connecting Studio remotely provides monitoring only. Cross-host dispatch and failover require additional infrastructure. Keep hard real-time motion control on dedicated controllers.

## Where does BehaviorTree.CPP fit?

The application owns device and service clients. NebulaBT decides which tasks can run. BehaviorTree.CPP decides which node runs next within a tree.

```mermaid
flowchart TD
  app["Host application"] --> api["TaskSpec + XML"]
  subgraph rt["NebulaBT Runtime"]
    api --> sched["Scheduling and resource leases"]
    sched --> tree["BehaviorTree.CPP"]
    sched --> state["Task state"]
    state --> journal["Journal and checkpoints"]
  end
  tree --> actions["NebulaAction / adapters"]
  actions --> io["Devices and services"]
  io -->|Completion| sched
  state --> ui["Studio"]
  state --> handle["TaskHandle"]
```

## Integrate with an existing C++ project

Start with one isolated flow such as reading a sensor. Keep your driver and [link the SDK](docs/tutorials/en/README.md#install) to an existing target.

```cmake
find_package(nebulabt CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE nebulabt::nebulabt)
```

1. Wrap one read in a [NebulaAction](docs/en/tutorials/actions.md) and register its XML tag. Complete native async calls with done. Move blocking calls to an [executor](docs/architecture/EXECUTORS.md).
2. Start with a default Engine. For an existing game or device loop, call `setExternalLoop()` before submitting and drive `poll()` regularly.
3. On a Linux Full build, call `engine.enableStudio()` and inspect the task at the returned private URL. Verify cancellation and timeouts before migrating another flow.

## Choose a build profile

| Profile | Use case | Default capabilities |
| --- | --- | --- |
| Core | Run tasks on a device | Trees, scheduling, persistence and adapter SDK |
| Lite | Observe a device from a workstation | Core plus recording and local Linux telemetry |
| Full | Development and debugging (default) | Lite plus embedded Studio UI, CLI and plugin tools |

[Build and install](docs/operations/PROFILES.md) · [Measure runtime memory](docs/operations/MEMORY.md)

## Performance and footprint

![Compute throughput, active process memory and static archive sizes](docs/performance/overview.svg)

| Decision | Observed in this run |
| --- | --- |
| Is it worth preparing a recurring tree? | Four-node submit P50 fell from 55.6 to 18.6 µs. One-time preparation cost about 459 µs. |
| What does adding workers cost? | From one to eight workers, compute throughput rose from 14,181 to 75,128 tasks/s. Submit P99 rose from 227 to 714 µs. |
| Can 1,000 NPCs always stay within 2 ms per frame? | All three runs had overruns. The scheduling budget provides no hard real-time guarantee. |

Linux x86-64, Xeon Platinum 8573C, GCC 14.2, Release. Runtime figures are medians of three Full runs. Archive sizes are single measurements excluding dependencies. Memory is process RSS with single-node waiting tasks. [Method and reproduction](docs/performance/README.md) · [Raw data](docs/performance/results.json)

## Engineering quality and reliability

The [CI workflow](.github/workflows/ci.yml) covers GCC 11/12, ARM64, embedded cross-compilation, ASan, UBSan, TSan, ROS 2, HTTP/MQTT loopback, Studio browser tests, installed SDK consumers and tutorial examples. [View recent runs](https://github.com/Super-DDG/NebulaBT/actions/workflows/ci.yml)

Before deployment, verify that producers [back off under load](docs/architecture/SCHEDULER.md), devices [confirm stop after cancellation](docs/en/tutorials/async.md) and [checkpoint recovery](docs/architecture/GROUP_RECOVERY.md) cannot duplicate external effects in your application.

## Learning path

| Goal | Next step |
| --- | --- |
| Get started | [Install the SDK](docs/en/getting-started/README.md) |
| Register an action | [Ports and blackboards](docs/en/tutorials/actions.md) |
| Handle device callbacks | [Timeouts and cancellation](docs/en/tutorials/async.md) |
| Coordinate tasks | [Priority and handoff](docs/en/tutorials/scheduling.md) |
| Choose a threading model | [Engines, executors and pools](docs/en/guides/choose.md) |
| Monitor remotely | [Studio handbook](docs/en/studio/README.md) |
| Check a contract | [C++ API](docs/en/reference/api.md) |
| Write a tree | [XML nodes and ports](docs/en/reference/nodes.md) |
| Investigate a stall | [Troubleshooting](docs/en/troubleshooting/README.md) |

## Contribute

Check the [roadmap](ROADMAP.md) and [changelog](CHANGELOG.md). When reporting a scheduling problem, include a minimal tree, build profile, expected result and observed wait state in your [issue](https://github.com/Super-DDG/NebulaBT/issues). See the [contribution guide](CONTRIBUTING.md) for build and test instructions.

## License and credits

NebulaBT is licensed under [Apache-2.0](LICENSE). Built on [BehaviorTree.CPP](https://github.com/BehaviorTree/BehaviorTree.CPP) by Davide Faconti and contributors. The vendored source retains its [MIT license](third_party/BehaviorTree.CPP/LICENSE).
