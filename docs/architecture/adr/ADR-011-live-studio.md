# ADR 011 — Read-only local telemetry with explicit field selection

Accepted for M08.1.

A browser needs a stream of updates and an application needs a predictable
observation boundary. Use an output-only pipe from a sampling thread to a
separate Python standard-library process. Keep sockets, slow clients and
browser dependencies out of the core. Hosts must handle pipe backpressure
and closure. The optional bridge binds to loopback and serves one UI and
one SSE endpoint at a fresh random path per process.

Batch active tree inspections on the scheduler. Terminal trees can be read
after cleanup. When the wait expires, return available diagnostics and suppress
another queued inspection until the first one is released. A job already
running cannot be interrupted. The wait budget does not bound serialization,
journal copies or total capture time.

Look up only the exact root keys configured for a task ID. An allowed object
includes nested values. Browser filtering is for convenience and does not
change the source policy. The browser can exclude blackboards from a new
download. A producer should never select confidential data.

Use bounded replay rather than durable storage. Sequence gaps are visible.
A new bridge session gets a new URL. Session loss does not affect workflow
recovery semantics. The viewer exposes no execution controls.
