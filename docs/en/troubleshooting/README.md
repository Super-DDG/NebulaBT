# Diagnose by symptom

[Handbook](../README.md) · [简体中文](../../zh-CN/troubleshooting/README.md)

Separate submission, runtime and device failures before interpreting the final log line.

| Symptom | Inspect | Next step |
| --- | --- | --- |
| Missing nebulabtConfig.cmake | Installation | Point CMAKE_PREFIX_PATH at build/sdk and reconfigure. |
| cannot make absolute path | Working directory and filename | Run label from build/learning. Use `./` or an absolute XML path. |
| Invalid handle | `task.error()` | Check registrations, ports, schema, resource requests and active IDs. |
| Stuck Queued | `engine.resourceSnapshot()` | Inspect owners, running limits and handoff confirmation. |
| Stuck Running | wait_reason in `task.snapshot()` | Check signal names, correlation IDs, external polling and completion callbacks. |
| TASK_TIMEOUT | `task.failures()` and timeline | Rule out scheduler blocking. Check whether the device already acted. |
| NODE_FAILURE / ACTION_EXCEPTION | Return values and exceptions | Add a reason with ctx.fail before returning FAILURE. |
| PORT_OUTPUT_ERROR | Direction, mapping and type | Compare declarations and writes with [Label](../tutorials/actions.md). |
| COMPENSATION_FAILED | `task.journal()` | Reconcile individual effects before repeating a group. |
| Studio connection failure | [Connection checks](../studio/README.md) | Verify profile and refresh the session. |

Include minimal XML, profile, driver mode and expected state in reports. Remove credentials and private blackboard values.

---

← [XML nodes and ports](../reference/nodes.md)
