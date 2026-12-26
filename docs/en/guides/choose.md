# Choose a concurrency model

[Handbook](../README.md) · [简体中文](../../zh-CN/guides/choose.md)

| Goal | Start with | Constraint |
| --- | --- | --- |
| Overlap device waits | Multiple submissions to one Engine | One scheduler per engine. Keep callbacks short. |
| Advance branches in one tree | Parallel | Shared tree context. Blocking work still stalls the driver. |
| Track independent order steps | [TaskGroup](../../architecture/TASK_GROUPS.md) | `max_parallel` counts admitted children including resource waits. |
| Isolate a synchronous SDK | [ThreadPoolExecutor](../../architecture/EXECUTORS.md) | Copy inputs. Workers return WorkResult and never mutate the tree. |
| Use independent scheduler threads | [EnginePool](../../architecture/ENGINE_POOL.md) | Assign resources to workers. A task's resources must share one owner. |
| Integrate a host loop | [External driving](../../integration/GAME_LOOP.md) | Poll regularly and budget work per frame. |

## Isolate a blocking read

Replace main.cpp in the [minimal project](../../tutorials/en/README.md#install) with the complete [blocking example](../../architecture/EXECUTORS.md). Two workers, a queue capacity of 32 and a read returning 42. Reduce the 500 ms deadline to 1 ms to trigger a timeout. Check `stopRequested()` and bound device I/O. A worker may still hold a device after expiry. Verify stop before reassignment.

## Limit backlog

Set `EngineLimits::max_active_tasks` for all active tasks, then `SchedulingOptions::max_running` for admitted work. Zero disables either cap. On active-limit rejection inspect the submission error and slow producers. Queue can wait for a running slot. Configure capacity before requesting units. Use one resource convention per name. [Backpressure](../../architecture/SCHEDULER.md) · [Leases](../../architecture/SCHEDULING.md)

## Transfer a result

```bash
./build/release/shift_handoff
```

Expect `P42: camera[1] -> packer[0]`. Find `inherit_blackboard_from` in the [source](../../../examples/shift_handoff.cpp). The destination receives a copy. Keep the source snapshot available. Explicit destination parameters win. Use application storage or messaging across processes.

---

← [From the wait chain to the failed frame](../studio/replay.md) · [Core API reference](../reference/api.md) →
