# ADR 010 — Inspect workflow waits from a portable recording

Accepted for M08.

A tree alone cannot explain why a task is still queued. Capture dependency
edges, task-level blockers, leases and recent message metadata together.
Follow waiting_for links rather than guessing ownership from the queue.
A reservation can block a later claimant before the reserving task owns anything.

The host chooses a sampling cadence and frame budget. The recorder does not
install lifecycle callbacks, create a thread or open a port. Samples combine
several reads and may span transitions. Full trees are opt-in because querying
a running tree involves the scheduler. Keep the default path usable in manual loops.

The CLI embeds the application and a JSON recording in one HTML file. Escape
less-than signs at the embedding boundary. Render imported labels as text.
Restrict page network access and omit event payloads, failure inputs, journal
bodies and blackboards. Identifiers, topic names, XML and logs can still contain
business information. Review exports before sharing.

The editor works on a separate XML document. Editing a recording cannot change
a running tree. Application-registered ports and custom nodes still require
validation in the target runtime.
