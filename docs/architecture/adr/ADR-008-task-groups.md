# ADR 008 — Schedule a validated DAG through child completion

Accepted for M06.

A parent holding a worker or device while waiting for its children could
prevent them from starting. Represent the group as a coordinator with no
worker or resource claim. Preflight the graph with Kahn's algorithm before
creating trees. Parse and validate all XML on the submitting thread.
This costs memory proportional to all prepared trees, even under a small
parallelism limit. Keep graphs bounded on embedded targets.

The scheduler alone advances the ready queue. A per-child continuation runs
after terminal state publication and resource release. Move it out of the
context before invocation to release ownership when the child finishes.
It does not replace the application's onFinished callback. An admitted child
keeps the group alive until cleanup, even if the user drops its handle.

The group mutex protects status, cancellation and result copies. Release it
during admission because user policy and logging hooks can re-enter the API.
An in-flight admission may finish during cancellation. The coordinator then
requests cancellation of that child too. Shutdown drains admitted children
and suppresses new admissions. Do not wait synchronously on the scheduler.
