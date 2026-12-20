# ADR-006 — Atomic phase leases and queue ordering

## Context

The original exclusive reservation queue prevents partial acquisition but
cannot represent readers or a finite compute budget. Holding every device for
the full task also reduces useful concurrency.

## Decision

Preserve priority and strict reservations by default. Rank eligible waiters
at dispatch using a single clock reading. Use the same conflict computation
for admission, dispatch and diagnostics. Serialize lease changes under the
engine mutex and never run application priority callbacks under that mutex.

Phase boundaries release all current leases and re-enter arbitration. They
cannot retain a subset while waiting for another resource. Restrict them to
stable sequential paths and disallow compensation trees until a recovery
protocol can reacquire each compensation's original resources.

## Consequences

The resource manager prevents circular hold-and-wait among its own phase
requests. It cannot prevent application-level cycles involving callbacks,
external locks or unavailable equipment. Capacity preemption is conservative.
An opt-in bypass policy trades strict ordering for utilization. Quarantines
block new acquisitions without revoking current ownership.
