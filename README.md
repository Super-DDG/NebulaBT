<p align="center"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/nebulabt-dark.svg"><img src="docs/images/nebulabt.svg" width="112" alt="NebulaBT logo"></picture></p>

# NebulaBT · 星云树

**Orchestrate concurrent tasks in C++17 for robots, embedded Linux, cloud services and games.** Describe the flow in XML, connect devices and services through C++ actions, and use Studio to see what each task is waiting for.

[简体中文](README.zh-CN.md) · [Illustrated tutorial](docs/tutorials/en/README.md) · [Examples](examples/README.md) · [Architecture](ARCHITECTURE.md) · [Documentation](docs/README.md) · [Changelog](CHANGELOG.md)

[![CI](https://github.com/Super-DDG/NebulaBT/actions/workflows/ci.yml/badge.svg)](https://github.com/Super-DDG/NebulaBT/actions/workflows/ci.yml)

![Studio recording at 420 ms with a task graph, blockers and timeline](docs/images/studio.png)

**Why is inspection stalled?** Inspect needs the camera held by Pick. Pick needs the arm held by Calibrate. Calibrate is waiting for a signal. You can follow this chain in the [offline recording](docs/tutorials/en/README.md#studio) without connecting any hardware.

## Run your first task

> M10.8 preview. The clone command selects the branch used in this tutorial.

On Linux, install Git, a C++17 compiler, Make and CMake 3.21+ for presets. BehaviorTree.CPP is vendored.

```bash
git clone --branch feature/m10-8-guide https://github.com/Super-DDG/NebulaBT.git
cd NebulaBT
cmake --preset release
cmake --build --preset release --target hello_tree inspection nebula -j 4
./build/release/examples/hello_tree/hello_tree
./build/release/inspection
./build/release/tools/nebula studio build/release/demo.html
```

The first program prints two greetings and a task report. The second runs the same inspection template twice. Expect `first: TASK_TIMEOUT`, then `second: SUCCESS`. Open the generated `build/release/demo.html` in a browser. The recorded Dispatch timeout is intentional.

![One inspection reaches its deadline. A second succeeds after a signal.](docs/images/inspection.svg)

The [inspection example](examples/inspection.cpp) uses a virtual clock. In a regular application, the engine owns a scheduler thread. Here is a complete program for the installed SDK.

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

## Choose a starting point

| Application | Question | Run or adapt |
| --- | --- | --- |
| Robotics | When can a recharge request take the drive base? | [Delivery and handoff](examples/robot_delivery/main.cpp) · [ROS 2](docs/ROS2.md) |
| Embedded Linux | How much work can a host loop run per frame? | [Simulated GPIO, UART and CAN](examples/embedded_board.cpp) |
| Cloud | How do you undo completed steps after a failure? | [Order fulfillment](examples/order_fulfillment/main.cpp) · [HTTP and MQTT](docs/CLOUD.md) |
| Games | How do you advance a decision with game time? | [NPC](examples/game_npc/main.cpp) · [Frame budgets](docs/GAME_LOOP.md) |
| Parallel tasks | How do two workers pass a part ID between stations? | [Snapshot handoff](examples/shift_handoff.cpp) |

## How a task runs

```mermaid
flowchart TD
  A["XML tree"] --> C["Engine"]
  B["TaskSpec"] --> C
  C --> D["Resources and scheduler"]
  D --> E["C++ actions"]
  E --> F["Device or service"]
  F -->|Callback| D
  C --> G["Task handle and journal"]
  G --> H["Studio"]
```

- **Concurrent tasks in one process** — start with an Engine. Return RUNNING for asynchronous work and use a completion callback. [Offload blocking I/O](docs/EXECUTORS.md).
- **Shared hardware** — declare exclusive, shared or capacity requests. Use cooperative yield points for handoff. [Scheduling](docs/SCHEDULING.md).
- **Parallel execution** — use an [engine pool](docs/ENGINE_POOL.md) for separate scheduler threads and [task groups](docs/TASK_GROUPS.md) for dependencies.
- **Recovery** — resume from committed checkpoints. External effects such as charges or actuator commands need application-level deduplication or reconciliation. [Recovery boundaries](docs/GROUP_RECOVERY.md).

## From editing to failure analysis

| Build a tree | Investigate a timeout |
| --- | --- |
| [![Studio canvas and XML inspector](docs/images/editor.png)](docs/images/editor.png) | [![Dispatch deadline on the replay timeline](docs/images/failure.png)](docs/images/failure.png) |
| Choose **行为树编辑** to arrange nodes, check ports and export XML. | Return to **运行诊断** and select **跳到失败** to inspect the missing Dispatch acknowledgement. |

[Follow the offline walkthrough](docs/tutorials/en/README.md#studio) · [Runtime architecture](ARCHITECTURE.md)

## Connect Studio

On Linux, call `std::cout << engine.enableStudio() << std::endl;` once and keep the engine alive. The default loopback port is 8765. Full builds serve the UI at the printed private URL. For a separate workstation, copy [studio/](studio/) and run `python3 studio/start.py` from its parent directory. Use SSH forwarding for remote devices. Treat the session URL as a credential.

## Reference

| Topic | Guides |
| --- | --- |
| Task design | [Actions, ports and blackboards](docs/USAGE.md) · [Templates](docs/TEMPLATES.md) · [Events](docs/EVENTS.md) |
| Diagnostics | [Studio](docs/STUDIO.md) · [Lifecycle](docs/LIFECYCLE.md) · [Live sessions](studio/README.md) |
| Deployment | [Core / Lite / Full](docs/PROFILES.md) · [Memory](docs/MEMORY.md) · [Backpressure](docs/SCHEDULER.md) · [Benchmarks](docs/benchmarks.md) |
| Extensions | [Adapters](docs/ADAPTERS.md) · [Plugin tooling](docs/PLUGIN_TOOLS.md) · [Roadmap](ROADMAP.md) |

NebulaBT is licensed under [Apache-2.0](LICENSE). Built on [BehaviorTree.CPP](https://github.com/BehaviorTree/BehaviorTree.CPP) by Davide Faconti and contributors. The vendored source retains its [MIT license](third_party/BehaviorTree.CPP/LICENSE).
