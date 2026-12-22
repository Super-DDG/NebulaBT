# NebulaBT · 星云树

[![ci](https://github.com/Super-DDG/NebulaBT/actions/workflows/ci.yml/badge.svg)](https://github.com/Super-DDG/NebulaBT/actions/workflows/ci.yml)

**A C++17 task orchestration runtime for robots, embedded Linux, cloud services and games.**

Run concurrent behavior trees in one process, coordinate shared resources, inspect failures
and resume from committed checkpoints. External effects require an adapter that can
deduplicate requests or reconcile outcomes.

[Architecture](ARCHITECTURE.md) · [Roadmap](ROADMAP.md) · [中文](README.zh-CN.md)

## Try Studio

Copy [studio/](studio/) to your workstation and run `python3 studio/start.py`. Connect to one or more engines through local ports or SSH forwards.

On Linux, call `std::cout << engine.enableStudio() << std::endl;` in your application.
Open the printed private URL to view all active tasks at the default loopback port 8765.
Run `./build/dev/studio_host` for a standalone example. No Python or CLI flags required.


Try `nebula-live --demo` on a POSIX host with Python 3. Open the printed local URL
to inspect a real running conveyor tree. [Live guide](docs/STUDIO_LIVE.md).

Run `nebula studio demo.html` and open the file locally. [Studio](docs/STUDIO.md)
shows task dependencies, resource reservations, owners and event waits in one view.
The offline editor and replay UI require no separate server or ZeroMQ.

## Start with a scenario

- [Robot delivery](examples/robot_delivery) waits for a stopped base before handing control to recharge.
- [Order fulfillment](examples/order_fulfillment) compensates completed steps in reverse order.
- [Game NPC](examples/game_npc) combines decisions with runtime guards.

## Features

| Highlight | Pain → Cure |
|---|---|
| Write business, not glue | C++17 callback-continuation nodes; async is native, no polling |
| Fail at load time, not at 3 a.m. | Typed blackboard + tree ↔ schema cross-validation |
| Failures speak human | Structured failure records with input snapshots + `explain(task_id)`; declared failure-code registry flags typos |
| Safety you cannot forget | Timeouts, retry budgets, watchdogs, cancel propagation and resource limits wrapped by the engine, not by authors |
| A crash is not the end | Power-safe journal (length-prefixed + CRC, torn-tail tolerant) + checkpoints + idempotency → resume |
| Compensation you cannot forget to write | `Compensable`: declare the undo next to the do; the engine runs them in reverse on failure (Saga) |
| Guards that hold while you run | `ReactiveGuard`: a blackboard condition re-checked for the whole subtree; violation halts it (application-level interlocks) |
| Trees are assets, not copies | Template trees + instance overrides; versioned tree packs |
| Testing is recording | Mocks and fault injection from the same capability interface; virtual clock; 200-round randomized crash/recovery property tests |
| An agent skeleton, guarded | `LLMDecision`: the LLM only picks a branch; hallucinations stop at the node boundary; a guard can veto mid-flight |
| One picture for the product team | Trees generate their own flow documentation |

## Architecture

```
┌─────────────────────────────────────────────────────────────┐
│ Industry adapters   ROS2 │ game engines │ HTTP / gRPC / DB   │
├─────────────────────────────────────────────────────────────┤
│ Capability layer    NebulaAction nodes + Mock generation     │
├─────────────────────────────────────────────────────────────┤
│ NebulaBT core       Scheduler (event-driven)                │
│                     Lifecycle (task state machine)           │
│                     Policy (timeout / retry / preemption)    │
│                     Failure (structured propagation)         │
│                     Journal (event sourcing, resume)         │
│                     Registry (tree packs, versioning)        │
├─────────────────────────────────────────────────────────────┤
│ Tree engine         BehaviorTree.CPP v4 (unmodified)         │
└─────────────────────────────────────────────────────────────┘
```

## Quick start

```cpp
#include <nebulabt/core/engine.hpp>
#include <nebulabt/sdk/action.hpp>

using namespace nebulabt;

// A synchronous node
class Greet : public NebulaAction {
public:
  BT::PortsList providedPorts() const override {
    return { BT::InputPort<std::string>("who") };
  }
  BT::NodeStatus start(NebulaCtx& ctx, const Done&) override {
    std::cout << "hello, " << ctx.in<std::string>("who") << "\n";
    return BT::NodeStatus::SUCCESS;
  }
};

// An async node: fire the call, return RUNNING, invoke done() from any thread
class FetchPrice : public NebulaAction {
public:
  BT::PortsList providedPorts() const override {
    return { BT::InputPort<std::string>("symbol"),
             BT::OutputPort<double>("price") };
  }
  BT::NodeStatus start(NebulaCtx& ctx, const Done& done) override {
    std::thread([symbol = ctx.in<std::string>("symbol"), done] {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      done(BT::NodeStatus::SUCCESS, {{"price", 3.14}});
    }).detach();
    return BT::NodeStatus::RUNNING;
  }
};

int main() {
  Engine engine;
  engine.registerAction("Greet", std::make_shared<Greet>());
  engine.registerAction("FetchPrice", std::make_shared<FetchPrice>());

  const char* xml = R"(
  <root BTCPP_format="v4">
    <BehaviorTree ID="hello">
      <Sequence>
        <Greet who="{user}"/>
        <ForEach array="{watchlist}" element="{symbol}">
          <FetchPrice symbol="{symbol}" price="{price}"/>
        </ForEach>
      </Sequence>
    </BehaviorTree>
  </root>)";

  TaskSpec spec;
  spec.task_type = "PRICE_CHECK";
  spec.params = { {"user", "nebula"}, {"watchlist", {"AAPL", "TSLA", "NVDA"}} };

  auto task = engine.submitFromText(xml, spec);
  task.wait();
  std::cout << task.explain().dump(2) << "\n";
}
```

Build:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/examples/hello_tree/hello_tree
./build/examples/robot_delivery/robot_delivery
(cd build && ctest --output-on-failure)
```

See [build profiles](docs/PROFILES.md) for Core (runtime), Lite (standalone Studio connection) and Full (default with CLI and embedded UI).
[Runtime memory](docs/MEMORY.md) covers active and released tasks, allocator usage and RSS across all profiles.

[Prepared templates](docs/TEMPLATES.md) reuse parsed XML across independent tasks and measure submission latency.

[Scheduler and backpressure](docs/SCHEDULER.md) covers batch admission, telemetry and four-producer benchmarks.

[EnginePool](docs/ENGINE_POOL.md) runs independent templates on multiple scheduler threads with worker affinity, global admission limits, resource ownership and per-worker Studio sessions.

Use C++17 and CMake 3.16+. Fresh builds disable Groot2 and YAML by default.
For live views, install ZeroMQ development files and configure with
`-DNEBULABT_WITH_GROOT2=ON`. BehaviorTree.CPP 4.11 is vendored in
`third_party/` — building needs no network; `-DNEBULABT_BT_CPP_VENDOR=OFF`
or `-DNEBULABT_BT_CPP_SOURCE_DIR=<path>` switches to a system/local BT.CPP instead.
**Platforms: Linux / POSIX** (journal fsync and time handling use POSIX
APIs; Windows is not supported).

## Tree packs: trees are versioned assets

Business trees ship as **packs** — a directory with a manifest:

```json
{
  "name": "delivery", "version": "1.2.0",
  "templates": {
    "deliver": { "tree": "deliver_item",
                 "schema": { "slots": { "target_item": {"type":"string","required":true} } },
                 "timeout_ms": 60000 }
  },
  "task_types": {
    "DELIVER_ORDER":      { "template": "deliver" },
    "DELIVER_ORDER_FAST": { "template": "deliver", "slot_defaults": {"grasp_retry": 1} }
  }
}
```

```cpp
engine.loadPack("packs/delivery/1.2.0");  // load = validate every tree (CI gate)
auto task = engine.submitTask(spec);      // task_type -> pack -> tree
engine.setCanary("delivery", "1.3.0", 10); // 10% of new tasks try the canary
```

Load-time validation rejects broken trees before any task runs. Variants are
template instances with slot defaults — not forked XML. Canary routing is a
deterministic task-id hash; recovery replays pin the original version.

## CLI

```
nebula validate <tree.xml> [schema.json] [--json]  # load-time validation (CI gate);
                                                   # --json is machine-readable (LLM feedback loop)
nebula journal  <file>                     # inspect persisted journals (frame format / JSONL)
nebula replay   <file> [--until N]         # resume dry-run: which checkpoints skip, what restores
nebula explain  <file> [task_id]           # post-mortem: timeline, checkpoints, outcome
nebula doc      <tree.xml>                 # tree -> mermaid flowchart
```

## Examples — one per industry, all CI-tested

| Example | Industry | Showcases |
|---|---|---|
| [hello_tree](examples/hello_tree) | any | 5-minute quick start: sync + async nodes, ForEach, explain |
| [robot_delivery](examples/robot_delivery) | robotics | data-driven search, checkpoint recovery, priority recharge, and drive-base handoff |
| [game_npc](examples/game_npc) | games | ReactiveFallback priority brain, WhileLoop patrol — and scenario E: LLM-driven decisions where a ReactiveGuard **vetoes the LLM mid-engage** when the player flees |
| [order_fulfillment](examples/order_fulfillment) | backend | payment fallback chains, retry wall-clock budget, Saga compensation via `Compensable`, schema-validated orders |
| [zero_compile](examples/zero_compile) | ops/orchestration | a resident host with generic primitives (Log/Wait/SetSlot/CheckSlot) — **new task types at runtime by dropping a pack directory, zero recompilation** |

Every example asserts its outcomes and runs as a CTest case — they are living
documentation, not screenshots.

## Resource scheduling

Tasks can queue by priority and request cooperative preemption for shared equipment.
During preemption, the task retains its resource leases until it reaches a `YieldPoint`.
The delivery demo covers a recharge task taking over the drive base after navigation
confirms a stop, followed by the original delivery resuming with the same handle.
See the [usage guide](docs/USAGE.md) for the action callback and queue policies.

## Device recovery and diagnostics in 1.4

`WaitForSignal` wakes tasks when a retained device value matches. Durable actions
can reconcile an unfinished request using the original operation key. Async
compensation keeps resource leases while it waits for results. Use
`nebula trace` to inspect recorded execution and `nebula replay` to preview
recovery, with exact pack version preflight and runtime rollback APIs.

See [CHANGELOG.md](CHANGELOG.md) for API and migration details.

## Crash recovery

[Durable task groups](docs/GROUP_RECOVERY.md) record child intent before admission,
retain completed outcomes and require reconciliation for interrupted work.

## Task groups

[Compose independent trees](docs/TASK_GROUPS.md) with parallel roots, dependency joins,
bounded concurrency and a choice of failure policies.

## Events and state

Use [events and commands](docs/EVENTS.md) for ordered notifications and correlated
replies. Check timestamped state for freshness before starting an operation.

## Coordinate shared resources

[Scheduling guide](docs/SCHEDULING.md) covers shared readers, bounded compute capacity,
queue aging, earliest deadlines and sequential lease changes. The default remains strict
priority reservation. Inspect owners and waiters with `engine.resourceSnapshot()`.

## Adapter plugins
Run `nebula plugin init Camera` to generate a C++ starter project. [Check dependencies and import its offline catalog in Studio](docs/PLUGIN_TOOLS.md).

Install a linked [adapter](docs/ADAPTERS.md) under multiple names with `engine.installAdapter(plugin, "Front")`. The [dual sensor example](examples/adapter_plugin.cpp) runs without hardware.

[ROS 2 integration](docs/ROS2.md) connects a host-owned service client and publisher without adding ROS dependencies to the runtime. See the [Jazzy loopback](examples/ros2/main.cpp).

[Cloud adapters](docs/CLOUD.md) use optional libcurl for HTTP GET/POST and MQTT publication. Run the [loopback](examples/cloud) to verify retry limits, idempotency keys and cancellation.

[Game loop](docs/GAME_LOOP.md) drives NPC trees with scaled game time and bounded frame dispatch. Try the [1,000 NPC benchmark](benchmarks/bench_game.cpp).

[Embedded Linux](docs/EMBEDDED.md) binds GPIO, UART and classic CAN callbacks to a bounded external loop. Try the [simulated board](examples/embedded_board.cpp).

## Blocking I/O

Use [bounded executors](docs/EXECUTORS.md) to isolate a blocking operation
from other tasks. Configure separate I/O and CPU pools, inspect scheduler
latency and test timeouts with a manual executor. Cancellation is cooperative.

## Why is a task waiting?

```cpp
for (const auto& task : engine.activeTasks()) {
  auto info = task.snapshot();
  std::cout << info.dump(2) << "\n";
}
```

A camera may be free but reserved for an earlier task waiting on the base.
Follow the direct IDs in `blocked_by` to find that task. Each snapshot is
independent. Use [lifecycle diagnostics](docs/LIFECYCLE.md) for timing,
observers and the difference between a lease and a reservation.

## Status

The default configuration registers 29 CTest cases for unit tests, concurrency
stress, CLI smoke, embedded trees, runtime regressions, randomized recovery,
and recovery after a forked process receives `SIGKILL`. Previous line coverage was ~90%
([report](docs/coverage.md)), and a recorded performance baseline
(~630 ns/tick, [benchmarks](docs/benchmarks.md)).
See the [roadmap](ROADMAP.md) for what's next.

Explicit non-goals: not a BPMN / human-workflow engine, not a rules engine,
single-process only (journal design leaves the door open).

## Language

- [English](README.md)
- [简体中文](README.zh-CN.md)
- **Usage guide / 使用文档:[docs/USAGE.md](docs/USAGE.md)** — from install to production: nodes, trees, schema, recovery, packs, testing, thread model

## Credits

Built on top of [BehaviorTree.CPP](https://github.com/BehaviorTree/BehaviorTree.CPP)
by Davide Faconti — vendored unmodified in `third_party/` (MIT, see its LICENSE);
NebulaBT does not modify it and would not exist without it.

## License

Apache-2.0
