# ADR 007 — Separate latest values from ordered messages

Accepted for M05.

Repeated signal values coalesce. This works for a level such as door-open but
cannot distinguish two operations on the same door. Retain one ordered log per
engine, with typed records and independent cursors. Only an engine-issued ID can
receive an acknowledgement. Keep expiring state separate from the log so a
telemetry refresh cannot consume command retention.

One log gives a total order and a single capacity budget. A busy topic can evict
another topic's data. Report gaps conservatively, even for filtered readers.
Acknowledgement lookup is linear in retained records. Cap history and payloads
appropriately. Durable delivery and reconciliation remain application concerns.
