# Live Studio

[中文手册](../zh-CN/studio/README.md) · [English handbook](../en/studio/README.md)

The [standalone workstation](../studio/README.md) starts independently with `python3 studio/start.py`. Disable NEBULABT_EMBED_STUDIO_UI to omit the runtime page while keeping the SSE endpoint.

## Embedded Linux server

Include `<nebulabt/core/engine.hpp>` and `<iostream>`. Start monitoring from the host thread.

```cpp
nebulabt::Engine engine;
std::cout << engine.enableStudio() << std::endl;
```

Open the full URL locally. Treat it as private. For a remote device forward the same
port with `ssh -N -L 127.0.0.1:8765:127.0.0.1:8765 user@device` first.
The example `./build/dev/studio_host` restarts monitoring on Enter and exits on EOF.

The default is 8765. Pass 0 for an ephemeral port or a specific port for a second engine.
A bind conflict throws std::system_error. Repeated calls reuse the current session.
Call `engine.disableStudio()` before switching ports. Serialize these calls on the host thread.
Destruction stops the server. With NEBULABT_WITH_STUDIO=OFF or outside Linux, enabling
throws std::runtime_error. The CLI and Python bridge are independent of this build option.

Sampling covers active tasks and tree inspection where available. Short tasks can fall
between samples. Use the recorder below for retained handles, named groups, selected
blackboard fields and replay across reconnects.

## Optional Python bridge

Build with tools enabled on a POSIX host and install Python 3.9 or later.
The Python bridge uses only the standard library. No additional runtime
dependency is required for the C++ recorder or the offline HTML.

```sh
cmake --preset dev
cmake --build --preset dev -j4
./build/dev/tools/nebula-live --demo
```

Open the printed loopback URL. The demo starts the real engine and a
Conveyor tree. Watch reading.position_mm change roughly four times per
second. Pause the display, scrub older samples, pin a field, filter changes
and return to live. Ctrl+C stops the bridge. To generate a portable
24-frame recording use `nebula studio conveyor.html --sample`.

## Host example

```cpp
#include <nebulabt/core/engine.hpp>
#include <nebulabt/core/studio.hpp>
#include <csignal>
#include <iostream>
#include <thread>

int main() {
  // Standalone POSIX example. Applications own their signal policy.
  std::signal(SIGPIPE, SIG_IGN);
  nebulabt::Engine engine;
  nebulabt::TaskSpec spec;
  spec.task_id = "Conveyor";
  spec.params["station"] = "Cell A-07";
  auto task = engine.submitFromText(R"(<root BTCPP_format="4"><BehaviorTree ID="Main">
    <WaitForSignal key="done"/></BehaviorTree></root>)", spec);
  if (!task) return 1;
  nebulabt::StudioOptions options;
  options.blackboard_keys[spec.task_id] = {"station"};
  nebulabt::StudioRecorder recorder(60, options);
  for (int i = 0; i < 12; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    recorder.capture(engine, {}, {task}, true);
    try { recorder.stream(std::cout); }
    catch (const std::exception&) { break; }
  }
  engine.publishSignal("done", true);
  return task.wait() == nebulabt::TaskState::Succeeded ? 0 : 2;
}
```

Link against nebulabt::nebulabt and run `./your_host | nebula-live`.
Reserve stdout for JSON Lines. Run the sampling loop on a dedicated host
thread. A slow or closed pipe can block or terminate an unprepared producer.
A stream ending leaves the final frames available until the bridge exits.

## Observation and privacy

- A single recorder should observe one engine from one serialized host context.
  Retain handles for finished tasks. Use distinct task IDs across the recording.
- Values are off by default. Each allowed root key is copied in full, including
  all nested JSON. Missing keys are absent. Reserved framework keys are rejected.
  Unsupported, null or oversize values are listed in board_omitted. The default
  serialized value limit is 4096 bytes. This is not a bound on conversion cost.
- The optional trees flag selects tree details independently of blackboard keys.
  Active inspections share one scheduler job. The default 150 ms host wait is
  configurable. Manual loops, scheduler callbacks, busy or full schedulers can
  yield inspection_error. Terminal tasks remain inspectable. Frames are samples,
  not atomic engine snapshots. Numeric plots are indexed by sample order.
- The bridge accepts one nebulabt.studio/1 frame per UTF-8 line, up to 1 MiB
  including newline. Times must be nondecreasing. Malformed records are counted.
  Use a trusted local source. The bridge buffers up to 120 frames and 16 MiB.
  Browsers can evict earlier for their own memory budget. A pause freezes the
  displayed buffer while the live window advances. Returning to live skips ahead.
- EventSource reconnects within a session. The Last-Event-ID cursor requests
  retained frames. Gaps and rejected lines appear in the header. The server
  uses an ephemeral port by default, or a fixed port with --port. Each startup
  creates a new private URL. Keep the link private and do not expose the server
  to other machines. This local diagnostic tool has no remote control API.
- Exports from C++ contain selected fields. Browser JSON download asks whether
  to include them. Canceling the prompt downloads a copy without blackboards.
  Task IDs, topics and diagnostic metadata remain present.
- To run the integration test, use Python Playwright with Chromium and run
  `python3 tests/studio_live.py build/dev/tools/nebula`.
