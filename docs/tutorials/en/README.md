# From a sensor timeout to a Studio replay

[Developer handbook](../../en/README.md) · [简体中文](../zh-CN/README.md) · [Documentation](../../README.md) · [Source examples](../../../examples/)

Follow a part through a simulated inspection station. First reproduce a timeout without sleeping. Then pass a part ID between workers. Finally use a separate order recording to investigate a stalled task. No robot, broker or cloud account is required.

## 1. Run a tree

Use Linux with Git, Make, CMake 3.16+ and a C++17 compiler. Skip the first two lines if you already have a checkout of main.

```bash
git clone https://github.com/Super-DDG/NebulaBT.git
cd NebulaBT
cmake --preset release
cmake --build --preset release --target hello_tree inspection shift_handoff nebula -j 4
./build/release/examples/hello_tree/hello_tree
```

Look for `hello, nebula!`, `hello, world!` and a JSON report. Open [hello_tree](../../../examples/hello_tree/main.cpp) and find the XML in main().

```mermaid
flowchart TD
  A["Sequence"] --> B["Greet reads user"]
  B --> C["ForEach reads the next symbol"]
  C -->|Available| D["FetchPrice starts async work"]
  D -->|done writes price| C
  C -->|Exhausted| E["Greet prints world"]
```

A **blackboard** stores values for one task. Change `spec.params["user"]` and rebuild hello_tree. Only the first greeting changes because `who="{user}"` reads a key while `who="world"` is a literal. FetchPrice starts work and returns RUNNING. Its completion callback resumes the flow. For production I/O, bound concurrency and handle late callbacks after cancellation. See [executors](../../architecture/EXECUTORS.md).

## 2. Make a deadline deterministic

```bash
./build/release/inspection
```

![Two runs on a virtual clock](../../images/inspection.svg)

[inspection.cpp](../../../examples/inspection.cpp) creates two independent tasks from a parsed template. The host controls both time and polling.

| Output | Cause |
| --- | --- |
| `first: TASK_TIMEOUT` | No part arrives. Advancing the clock by 50 ms reaches the deadline. |
| `second: SUCCESS` | The first poll reaches the wait node. Publishing part.ready and polling again completes the tree. |

Exit code 0 means both assertions passed. Try adding `engine.publishSignal("part.ready", true);` before the first advanceTime call. The first task now succeeds and the program exits with 2. Revert the change. Signals can outlive a task, so use [correlated events](../../architecture/EVENTS.md) for distinct parts.

### Hand off the part

```bash
./build/release/shift_handoff
```

Expect `P42: camera[1] -> packer[0]`. Find these lines in [shift_handoff.cpp](../../../examples/shift_handoff.cpp).

```cpp
options.resource_workers["camera"] = 1;
inspect.params["part"] = "P42";
pack.inherit_blackboard_from = a.task.taskId();
auto b = pool.submitTemplate("stage", pack, 0, a.worker);
```

The camera belongs to worker 1. The packer defaults to worker 0. The final call selects worker 0 and reads a retained snapshot from a.worker. Explicit destination parameters win. This copies data between two tasks. A single task cannot claim resources owned by different workers. See [pool routing](../../architecture/ENGINE_POOL.md).

<a id="studio"></a>

## 3. Trace a blocker in Studio

```bash
./build/release/tools/nebula studio build/release/demo.html
```

Open the resulting HTML locally. This nine-frame recording intentionally ends with Dispatch FAILED. The UI labels below match the Chinese controls in the screenshots.

![Inspect waiting at 420 ms](../../images/studio.png)

1. Select Inspect at 420 ms. Solid edges show dependencies. Dashed orange edges point to blockers.
2. Follow the chain in the right panel. Pick holds the camera and needs the arm. Calibrate holds the arm and waits for arm.ready. Check **资源** (resources) to verify ownership.
3. Click **跳到失败** (jump to failure). Confirm TASK_TIMEOUT for Dispatch. Select **回看这一帧** (review frame) and check the correlation ID under **事件** (events). Verify the external outcome before retrying a command with side effects.

![Dispatch misses its deadline](../../images/failure.png)

Choose **行为树编辑** (tree editor). Place nodes on the canvas, inspect the ports and export a copy of the XML. Validate it in a host with matching actions registered. Offline edits leave live tasks unchanged.

![Node library, canvas and XML](../../images/editor.png)

### Connect a live process

Use the default Full build and keep the terminal open.

```bash
cmake --build --preset release --target studio_host -j 4
./build/release/studio_host
```

- **Local.** Open the printed private URL to inspect Conveyor and Inspection. Enter restarts monitoring and rotates the link. EOF exits.
- **Remote.** Copy [studio/](../../../studio/) to your workstation. Run `python3 studio/start.py` from its parent directory. Enter the SSH destination and paste the device URL. See [connection details](../../../studio/README.md).
- **Your application.** Call `std::cout << engine.enableStudio() << std::endl;` once and keep the engine alive. The default listener uses loopback port 8765. Keep session URLs out of shared logs.

<a id="install"></a>

## 4. Link an external CMake application

From the repository root, build the default targets before installing.

```bash
cmake --build --preset release -j 4
cmake --install build/release --prefix "$PWD/build/sdk"
mkdir -p build/my_app
```

Save the following as `build/my_app/CMakeLists.txt`.

```cmake
cmake_minimum_required(VERSION 3.16)
project(my_app LANGUAGES CXX)
find_package(nebulabt CONFIG REQUIRED)
add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE nebulabt::nebulabt)
```

Reuse the inspection source to verify your installation before adding custom actions.

```bash
cp examples/inspection.cpp build/my_app/main.cpp
cmake -S build/my_app -B build/my_app/out -DCMAKE_PREFIX_PATH="$PWD/build/sdk"
cmake --build build/my_app/out
./build/my_app/out/my_app
```

## 5. Troubleshooting

| Symptom | First check |
| --- | --- |
| Missing preset | Run from the repository root with CMake 3.16 or newer. |
| Missing nebulabtConfig.cmake | Point CMAKE_PREFIX_PATH at the install prefix, here build/sdk. |
| Invalid task handle | Read task.error() and check registrations, ports and resource requests. |
| No progress | Read task.snapshot().wait_reason. Keep polling in host-driven mode. |
| Connection refused | Check the current URL, port and [profile](../../operations/PROFILES.md). Core omits the live server. |
| Restart required | Plan checkpoints and idempotent external operations before enabling [recovery](../../architecture/GROUP_RECOVERY.md). |
