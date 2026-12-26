# Events, state and command acknowledgements

Use a signal for a retained level, state for a timestamped fact, and an event
for each occurrence. For commands, subscribe in the host before submitting XML.

```cpp
nebulabt::Engine engine;
auto worker = engine.subscribe("prepare", nebulabt::EventKind::Command);
engine.setState("stock", true, 5000);
auto task = engine.submitFromText(R"(
<root BTCPP_format="4"><BehaviorTree ID="order">
  <Sequence>
    <CheckState key="stock" equals="true" max_age_ms="1000"/>
    <SendCommand topic="prepare" payload="42" command_id="{cid}"/>
    <WaitForAck command_id="{cid}" value="{reply}"/>
  </Sequence>
</BehaviorTree></root>)");
// On the host's event loop, outside the scheduler, drain readEvent(worker).
// For each Ready record, perform the work and then call
// engine.acknowledge(record.correlation_id, result).
```

- Each cursor starts at the current tail. Copy it for another reader. One
  caller owns each mutable cursor. Empty filters are wildcards. To replay,
  set after to the last processed sequence from this engine. Empty means
  caught up. Gap leaves the cursor unchanged. Reconcile before resubscribing.
- WaitForEvent matches notifications only. It starts at first tick unless
  after is provided. Use sequence as the next after to preserve bursts.
  Optional correlation_id narrows the match. The value port returns JSON.
- SendCommand accepts a JSON literal and emits an opaque ID. Only the first
  acknowledgement of a retained command is accepted. A retained reply can
  be read before or after the wait starts. WaitForAck success means receipt,
  including negative replies. Validate the business result separately.
  Set task deadlines. Cancellation does not undo remote side effects.
- EngineLimits defaults to 1024 records and 256 state keys. Zero removes
  the respective count limit. Bound payload bytes in the host. DropOldest
  evicts the head. RejectNewest requires explicit discardEventsThrough to
  free capacity, including for replies. Keep commands until acknowledged and
  replies until consumed. Shrinking capacity immediately evicts oldest data.
  eventStats reports sequence, retained, dropped and rejected counts.
- getState expires at age >= ttl_ms. max_age_ms is inclusive. Zero disables
  each check independently. Expired entries are reclaimed lazily. CheckState
  is synchronous. State changes do not tick trees.
- Events and state live in one Engine. Never reuse cursors across restarts.
  Missing commands and lost history fail waits with event_gap. Snapshots
  expose waiting_events. Enable node tracing for event_consumed metadata.
