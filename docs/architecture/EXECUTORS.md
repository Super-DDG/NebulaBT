# Isolate blocking work

Keep short, synchronous actions and native asynchronous APIs on the normal
`registerAction` path. Use `registerBlockingAction` for a blocking library call
whose result can be safely discarded. It copies inputs on the scheduler,
runs the function on a supplied executor and routes the result through Done.
Only the scheduler touches the tree and writes output ports.

```cpp
#include <nebulabt/core/engine.hpp>
#include <chrono>
#include <iostream>
#include <thread>
using namespace std::chrono_literals;

int main() {
  auto io = std::make_shared<nebulabt::ThreadPoolExecutor>(2, 32);
  nebulabt::Engine engine;
  engine.setSlowActionThreshold(10ms);
  engine.registerBlockingAction("Read", io, [](const nebulabt::WorkContext& w) {
    for (int i = 0; i < 3; ++i) {
      if (w.cancellation.stopRequested())
        return nebulabt::WorkResult{BT::NodeStatus::FAILURE, {}};
      std::this_thread::sleep_for(5ms);
    }
    return nebulabt::WorkResult{BT::NodeStatus::SUCCESS, {{"value", 42}}};
  }, {BT::OutputPort<int>("value")}, 500ms);
  auto task = engine.submitFromText(R"(
    <root BTCPP_format="4"><BehaviorTree ID="T">
      <Read value="{answer}"/>
    </BehaviorTree></root>)");
  if (!task || task.waitFor(2s) != nebulabt::TaskState::Succeeded) return 1;
  std::cout << task.explain(true).at("blackboard").at("answer") << '\n';
}
```

## Ownership and cancellation

- WorkContext contains a task ID, task type, input snapshot and cancellation token.
  XML literals are strings. Remapped blackboard values use the existing JSON
  conversion. Explicitly bind required inputs. Captures must be thread-safe
  and remain valid until the worker exits, even after the task has ended.
- A positive relative deadline starts at action activation, including queue time.
  Zero disables it. The engine timer and worker compete for one result. The first
  wins. Timer delivery depends on scheduler progress, including manual polling.
- Halt invalidates the completion and requests cancellation. A cooperative handoff
  requests cancellation and waits for the worker's result. Canceled queued jobs
  skip user code when dequeued but still occupy a queue slot until then.
- Expiry can finish the node while the underlying call continues. A lease may
  already be released by then. Use bounded device I/O and an explicit
  stop/acknowledgement protocol with a custom NebulaAction for physical handoff.
  Durable effects require their own operationId and recovery adapter.
- Worker functions must return SUCCESS or FAILURE. A failure may carry
  `__fail_code` and `__fail_message`. Exceptions become WORK_EXCEPTION.
  No code forcibly stops a C++ thread.

## Capacity and shutdown

Use separate pools to keep CPU work from exhausting the I/O budget. Capacity
counts queued jobs, in addition to the fixed number of workers. Admission
returns immediately on saturation. Schedule retries with a bounded delay.
Never synchronously wait for work submitted to the same saturated pool.

| Failure | Meaning |
| --- | --- |
| EXECUTOR_FULL | Waiting queue at capacity |
| EXECUTOR_CLOSED | Pool no longer admits jobs |
| WORK_TIMER_UNAVAILABLE | Could not reserve a deadline timer, no work submitted |
| WORK_DEADLINE | Timer won the activation |
| WORK_CANCELED | Handoff requested before execution |
| WORK_EXCEPTION | Worker function threw |

The host can share pools across engines. Stop producers, call close() to
reject new jobs, then complete or cancel tasks and release the final pool
owner on the host thread. Destruction there joins all workers and can block
on an uncooperative call. If the last reference is released by a worker,
threads detach and retain shared queue state until drained to avoid self-join.
Do not capture the pool strongly in a long-lived job unless required.

## Diagnostics and tests

`pool->stats()` exposes current queue depth, running jobs, accepted, rejected,
completed, uncaught raw job exceptions and closed status. Completed includes
skipped jobs. Action exceptions are reported on the task and do not escape
the adapter. `engine.schedulerStats()` reports maximum queue delay, maximum
action start time, slow start count and current job duration in steady-clock
milliseconds. Maximum timer lateness uses the scheduler clock. A positive
slow threshold logs synchronous starts returning at or above the threshold.
It does not measure time spent on a worker.

Implement Executor::trySubmit to integrate a host executor. An accepted job
must run once and must never be executed inline by trySubmit. Rejection must
not retain a job. For deterministic tests, use testkit::ManualExecutor from
`<nebulabt/testkit/manual_executor.hpp>`. Pump the engine, call runNext() from
the test driver, then pump again. See [tests](../../tests/test_executor.cpp).

Run `./build/dev/benchmarks/nebulabt_isolation_bench` after the dev build.
The experiment compares ten unrelated task submissions during a simulated
100 ms blocking action in each mode. It includes XML construction and the
polling granularity of waitFor. It does not establish a real-time bound.
