# ADR-004 — Runtime boundaries and build defaults

## Context

A new checkout previously required ZeroMQ even for headless tasks. Recovery,
compensation and routing shared one implementation file with lifecycle code.

## Decision

Keep BehaviorTree.CPP unmodified. Ignore its generated local editor configuration.
Make Groot2 opt-in on fresh builds and test the enabled path separately.
Split journal/checkpoint, compensation and routing definitions into private
translation units. Retain the existing synchronization, public types and callback
contracts. Keep domain adapters outside core scheduling.

## Consequences

Applications using live visualization must explicitly enable it on fresh builds.
Existing caches retain their choice. No new link target or journal migration is
required. EngineCore still owns shared state. Further separation requires tests
for cancellation, durability and shutdown ordering.
