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

[简体中文](README.zh-CN.md) · [Quick start](#quickstart) · [Tutorial](docs/tutorials/en/README.md) · [Examples](examples/README.md) · [Developer handbook](docs/en/README.md) · [Documentation](docs/README.md) · [Architecture](ARCHITECTURE.md)

[![CI](https://github.com/Super-DDG/NebulaBT/actions/workflows/ci.yml/badge.svg)](https://github.com/Super-DDG/NebulaBT/actions/workflows/ci.yml)

## Why NebulaBT?

**The camera works. Why is inspection stuck?** Inspect needs the camera held by Pick. Pick needs the arm held by Calibrate. Calibrate is waiting for a signal. The clue you need is `arm.ready`, three steps away from the task that looks stuck.

As workflows grow, each callback can end up deciding what runs next, who owns a device, how long to wait and how to recover. NebulaBT gives each decision a place.

| Problem | How to handle it |
| --- | --- |
| Changing retry order touches several callbacks | Compose sequences, fallbacks and retries in reusable [tree templates](docs/TEMPLATES.md). |
| Waiting for a sensor stalls unrelated tasks | Return RUNNING and wake tasks with [events](docs/EVENTS.md), or move blocking calls to an [executor](docs/EXECUTORS.md). |
| Delivery and charging both need the drive base | Declare exclusive access and priority. [Yield cooperatively](docs/SCHEDULING.md) at a safe handoff point. |
| Some stations can run in parallel while others depend on earlier results | Express dependencies with [task groups](docs/TASK_GROUPS.md). Use an [engine pool](docs/ENGINE_POOL.md) for independent scheduler threads. |
| A step fails or the process restarts | Define compensating actions and recover from committed [checkpoints](docs/GROUP_RECOVERY.md). Reconcile or deduplicate external effects such as charges and device commands. |

## From callbacks to a behavior tree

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

## Trace a blocker in Studio

Open the offline demo generated in the quick start. Select Inspect at **420 ms**, follow the chain to Pick and Calibrate, then open **资源** (resources) to check who holds the arm.

![Studio recording at 420 ms with a task graph, blockers and timeline](docs/images/studio.png)

| Build a tree | Investigate a timeout |
| --- | --- |
| [![Studio canvas and XML inspector](docs/images/editor.png)](docs/images/editor.png) | [![Dispatch deadline on the replay timeline](docs/images/failure.png)](docs/images/failure.png) |
| Choose **行为树编辑** to arrange nodes, check ports and export XML. | Return to **运行诊断** and select **跳到失败** to inspect the missing Dispatch acknowledgement. |

[Follow the offline walkthrough](docs/tutorials/en/README.md#studio) · [Runtime architecture](ARCHITECTURE.md)

On Linux, call `std::cout << engine.enableStudio() << std::endl;` once and keep the engine alive. The default loopback port is 8765. Full builds serve the UI at the printed private URL. For a separate workstation, copy [studio/](studio/) and run `python3 studio/start.py` from its parent directory. Use SSH forwarding for remote devices. Treat the session URL as a credential.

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
| Game AI | How does a guard interrupt patrol when a player approaches? | [Guard NPC](examples/game_npc/main.cpp) reacts to changing conditions. See [frame budgets](docs/GAME_LOOP.md) for game loop integration. |
| AI-assisted decisions | What if conditions change after a model chooses to engage? | [Mock model scenario E](examples/game_npc/main.cpp) uses ReactiveGuard to halt the action when the condition becomes false. |

**Connect your system**　[ROS 2 services and topics](docs/ROS2.md) · [Board I/O](docs/EMBEDDED.md) · [HTTP requests and MQTT notifications](docs/CLOUD.md). Each integration has its own dependencies and test setup.

<details>
<summary>How could these examples fit together on a factory test line?</summary>

Consider a design where power and communication checks can run independently but stations share a test instrument.

1. Express prerequisites with a [TaskGroup](examples/learning/workflow.cpp). Write factory settings only after both checks succeed.
2. Request the same exclusive resource for each step using the instrument, as in the [camera queue](examples/learning/queue.cpp). Correlate replies per check so a delayed response cannot satisfy the next unit.
3. On a communication timeout, record the failure and reconcile device state before retesting. Use [Studio](docs/en/studio/replay.md) to distinguish waiting for a lease from waiting for a reply.

A deployment still needs instrument drivers, report storage and hardware interlocks.

</details>

<a id="quickstart"></a>

## Run your first task

On Linux, install Git, a C++17 compiler, Make and CMake 3.21+ for presets. BehaviorTree.CPP is vendored.

```bash
git clone https://github.com/Super-DDG/NebulaBT.git
cd NebulaBT
cmake --preset release
cmake --build --preset release --target hello_tree inspection order_fulfillment nebula -j 4
./build/release/examples/hello_tree/hello_tree
./build/release/inspection
./build/release/examples/order_fulfillment/order_fulfillment
./build/release/tools/nebula studio build/release/demo.html
```

The first program prints two greetings and a task report. The second runs the same inspection template twice. Expect `first: TASK_TIMEOUT`, then `second: SUCCESS`. The third verifies the three order scenarios above. Open the generated `build/release/demo.html` in a browser. The simulated shipping failure and the recorded Dispatch timeout are intentional.

![One inspection reaches its deadline. A second succeeds after a signal.](docs/images/inspection.svg)

The [inspection example](examples/inspection.cpp) uses a virtual clock. In a regular application, the engine owns a scheduler thread. Here is a complete program for the installed SDK.

<details>
<summary>Show the complete C++ program</summary>

```cpp
#include <nebulabt/core/engine.hpp>
#include <iostream>

int main() {
  nebulabt::Engine engine;
  auto task = engine.submitFromText(R"(
    <root BTCPP_format="4">
      <BehaviorTree ID="Main"><AlwaysSuccess/></BehaviorTree>
    </root>)");
  if (!task) {
    std::cerr << task.error() << '\n';
    return 1;
  }
  return task.wait() == nebulabt::TaskState::Succeeded ? 0 : 2;
}
```

Install with `cmake --build --preset release -j 4` and `cmake --install build/release --prefix "$PWD/build/sdk"`. Use [find_package and the exported target](docs/tutorials/en/README.md#install) in your CMake project.

</details>

## Where does BehaviorTree.CPP fit?

BehaviorTree.CPP decides which node runs next inside one tree. NebulaBT manages the lifetimes, resource admission and wakeups of multiple trees. Your application owns the drivers and actions. Studio can connect independently or replay a recording.

```mermaid
flowchart TD
  A["Application submits XML and TaskSpec"] --> B["NebulaBT Engine"]
  B --> C["Resource arbitration and scheduling"]
  C --> D["BehaviorTree.CPP ticks one tree"]
  D --> E["C++ actions"]
  E -->|Async completion| C
  B --> F["Task state and blockers"]
  F --> G["Application reads task handle"]
  F --> H["Studio live diagnostics"]
```

**Scope.** One Engine uses a single scheduler thread by default. A game or device loop can drive it with `poll()`. Services can orchestrate orders within a process. Cross-host dispatch and failover require separate infrastructure. Keep hard real-time motion control on a dedicated controller. For a few synchronous steps, ordinary functions are usually simpler.

## Choose a build profile

| Profile | Use case | Default capabilities |
| --- | --- | --- |
| Core | Run tasks on a device | Trees, scheduling, persistence and adapter SDK |
| Lite | Observe a device from a workstation | Core plus recording and local Linux telemetry |
| Full | Development and debugging (default) | Lite plus embedded Studio UI, CLI and plugin tools |

[Build and install](docs/PROFILES.md) · [Measure runtime memory](docs/MEMORY.md)

## How much time does reusing a template save?

| Submission path | Submit P50 | Completion P50 | Completion P99 |
| --- | ---: | ---: | ---: |
| Parse XML each time | 56.5 µs | 93.8 µs | 516.1 µs |
| Reuse a prepared template | 18.8 µs | 54.4 µs | 359.7 µs |

One Linux run on a Xeon Platinum 8573C with GCC 14.2, Full Release, commit `01da572`. Each path ran a four-node tree with 100 warmups and 5,000 samples, waiting for completion before submitting again. Both timings start at submission. One-time template preparation took about 179 µs separately. This serial workload cannot predict concurrent throughput or real-time bounds.

[Reproduce the benchmark](docs/TEMPLATES.md) · [Scheduler stress tests](docs/SCHEDULER.md) · [Pool benchmarks](docs/ENGINE_POOL.md)

## Reference

| Topic | Guides |
| --- | --- |
| Task design | [Actions, ports and blackboards](docs/en/tutorials/actions.md) · [Templates](docs/TEMPLATES.md) · [Events](docs/EVENTS.md) |
| Diagnostics | [Studio](docs/STUDIO.md) · [Lifecycle](docs/LIFECYCLE.md) · [Live sessions](studio/README.md) |
| Deployment | [Core / Lite / Full](docs/PROFILES.md) · [Memory](docs/MEMORY.md) · [Backpressure](docs/SCHEDULER.md) · [Benchmarks](docs/benchmarks.md) |
| Extensions | [Adapters](docs/ADAPTERS.md) · [Plugin tooling](docs/PLUGIN_TOOLS.md) · [Roadmap](ROADMAP.md) |

## Contribute

Check the [roadmap](ROADMAP.md) and [changelog](CHANGELOG.md). When reporting a scheduling problem, include a minimal tree, build profile, expected result and observed wait state in your [issue](https://github.com/Super-DDG/NebulaBT/issues). See the [contribution guide](CONTRIBUTING.md) for build and test instructions.

## License and credits

NebulaBT is licensed under [Apache-2.0](LICENSE). Built on [BehaviorTree.CPP](https://github.com/BehaviorTree/BehaviorTree.CPP) by Davide Faconti and contributors. The vendored source retains its [MIT license](third_party/BehaviorTree.CPP/LICENSE).
