# ADR 009 — Persist child intent and reconcile unknown outcomes

Accepted for M07.

A durable log and an external device cannot share an atomic commit. Persist
intent before child admission, then record terminal state before releasing
successors. A surviving intent could mean zero, partial or full execution.
Require an authoritative decision for every such child. Apply the complete
decision set in one snapshot before admitting work. Query callbacks must be
repeatable because an interrupted recovery can ask the same questions again.

Use one exclusive session through group completion. Local snapshots reuse
journal framing but reject damaged tails because each file contains exactly
one complete state. Write a private temporary file, sync it, atomically
rename it and sync its parent directory. The lock file survives replacement.
Any write error stops new admissions, requests sibling cancellation and
fails the group after cleanup. A failed write may have reached disk.

The current backend performs synchronous full snapshots under the group
mutex on the scheduler or calling thread. This trades throughput and latency
for a small recovery protocol. Evaluate storage latency and write endurance
before deployment. A dedicated engine can isolate durable work. Group storage
callbacks must not call back into the group or engine.
