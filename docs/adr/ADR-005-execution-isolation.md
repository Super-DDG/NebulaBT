# ADR-005 — Explicit isolation of blocking actions

## Context

Tree nodes and the blackboard have scheduler-thread affinity. A single
blocking start delays timers and all other task progress in the engine.
Third-party C++ calls cannot be interrupted safely by the scheduler.

## Decision

Keep the callback bridge and the existing single writer. Make offloading
explicit and inject bounded executors per registration. Workers consume
copies, signal a single completion, and observe cooperative cancellation.
Use the existing engine timer for node deadlines and a steady clock for
scheduler health. No worker threads are created by default.

## Consequences

Applications own concurrency budgets and can isolate CPU and I/O workloads.
Timing out discards late results but does not undo external effects. Do not
infer physical quiescence from a logical timeout. The manual executor permits
deterministic tests of admission and timer ordering. See [usage](../EXECUTORS.md).
