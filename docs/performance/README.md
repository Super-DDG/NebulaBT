# NebulaBT · Performance / 性能实测

[中文](#zh) · [English](#en) · [Raw results / 原始数据](results.json) · [Source revision](https://github.com/Super-DDG/NebulaBT/tree/1f35b24c20627c5c12797b32133d84d4ffbb1853)

![EnginePool, RSS and static library size](overview.svg)

<a id="zh"></a>

## 测试条件与读法

Linux x86-64 云端环境，Xeon Platinum 8573C，GCC 14.2，Release，运行时为 Full。各项目顺序执行三轮，表中取每一列三次结果的中位数，包括每轮各自统计的分位数。没有把各轮样本混在一起。构建体积每档测一次。共享机器负载、可用 CPU 和分配器都会影响结果。

- **短任务**。四节点树，每条路径预热 100 次、采样 5,000 次，等一个任务完成才提交下一个。模板准备一次的中位耗时为 458.6 µs，未计入下表。首动作时间从调用提交接口开始，包括构树和排队，不能当作纯调度唤醒延迟。
- **并行负载**。8 个生产者各保留最多 32 个在途句柄。每档 8,192 个任务。Empty 执行 AlwaysSuccess，Compute 每任务做 5,000 步数值积分。吞吐上升的同时提交尾延迟也可能上升。
- **内存**。每个规模新启一个进程，使用虚拟时钟、外部驱动和一个 Hold 节点，关闭终态黑板保留。图中为进程驻留内存，含库和分配器。按一万任务时的增量估算约 8 KiB/任务，仅限此工作负载。
- **游戏**。1,000 个模拟 NPC 各更新 8 次，每帧推进 16 ms 游戏时间，预算 128 个作业、2 ms。统计引擎推进时间，不含渲染。三轮均有超预算帧，不应依赖该预算提供硬实时保证。
- **体积**。只测 libnebulabt.a 文件，不含 BehaviorTree.CPP 等外部依赖。静态库体积不能直接预测最终应用体积或运行内存。比较同一应用可按[构建档位](../operations/PROFILES.md)运行安装测试。

<a id="en"></a>

## Method and limits

Linux x86-64 cloud host, Xeon Platinum 8573C, GCC 14.2, Release, Full runtime. Each column reports the median of three runs, including per-run percentiles. Archive sizes are single measurements. CPU availability, host load and allocator behavior affect these results.

- **Latency.** Four-node tree, 100 warmups and 5,000 samples per path. One task at a time. Median one-time preparation cost of 458.6 µs is excluded. First-action time starts at submission and includes construction and queueing.
- **Pool.** Eight producers with up to 32 outstanding handles each. Each configuration runs 8,192 tasks. Empty runs AlwaysSuccess. Compute integrates 5,000 numerical steps per task. Higher throughput can coincide with longer submission tails.
- **Memory.** Fresh process per task count, virtual clock, external loop, one Hold node and no terminal blackboard retention. RSS includes libraries and allocator overhead. At 10,000 tasks the increase averages about 8 KiB per task for this workload.
- **Game.** 1,000 simulated NPCs, eight updates each, 16 ms of game time per frame, 128 jobs and 2 ms per tick. Timings exclude rendering. All runs exceeded the budget on some frames.
- **Size.** The static archive excludes dependencies such as BehaviorTree.CPP. Final executable size and runtime memory differ. See [profile tests](../operations/PROFILES.md) for a linked consumer comparison.

## Latency / 延迟 (µs)

| Path | Endpoint / 终点 | P50 | P95 | P99 |
| --- | --- | ---: | ---: | ---: |
| XML | Submit / 提交返回 | 55.6 | 158.6 | 358.2 |
| Prepared | Submit / 提交返回 | 18.6 | 44.4 | 165.4 |
| XML | First action / 首动作 | 72.6 | 245.6 | 548.1 |
| Prepared | First action / 首动作 | 34.7 | 129.0 | 374.8 |
| XML | Completion / 完成 | 93.0 | 322.6 | 695.1 |
| Prepared | Completion / 完成 | 53.6 | 203.6 | 506.6 |

## EnginePool

| Workers | Empty tasks/s | Submit P99 (µs) | Compute tasks/s | Submit P99 (µs) |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 25,937 | 411.7 | 14,181 | 226.9 |
| 2 | 53,187 | 320.0 | 32,008 | 429.8 |
| 4 | 83,218 | 645.4 | 56,742 | 304.4 |
| 8 | 94,820 | 593.2 | 75,128 | 713.5 |

## Process RSS / 进程驻留内存 (MiB)

| Tasks | Idle / 创建引擎后 | Active / 全部运行中 |
| ---: | ---: | ---: |
| 1 | 3.79 | 4.18 |
| 100 | 3.86 | 4.89 |
| 1,000 | 3.79 | 11.87 |
| 5,000 | 3.86 | 42.86 |
| 10,000 | 3.86 | 82.04 |

## Game loop / 游戏帧

| Run | Frames | P50 (µs) | P95 (µs) | Max (µs) | Over 2 ms / 超预算帧 |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 412 | 1,898 | 1,996 | 3,390 | 18 |
| 2 | 455 | 1,853 | 2,004 | 5,230 | 23 |
| 3 | 482 | 1,841 | 2,043 | 2,613 | 33 |

## Reproduce / 在仓库根目录复测

```bash
cmake --preset release
cmake --build build/release -j 4 --target nebulabt_templates_bench nebulabt_game_bench nebulabt_engine_pool_bench nebulabt_memory_bench
for run in 1 2 3; do
  ./build/release/benchmarks/nebulabt_templates_bench
  ./build/release/benchmarks/nebulabt_game_bench
  ./build/release/benchmarks/nebulabt_engine_pool_bench
  for n in 1 100 1000 5000 10000; do
    ./build/release/benchmarks/nebulabt_memory_bench "$n" base
  done
done
for profile in core lite full; do
  cmake --preset "$profile"
  cmake --build "build/$profile" --target nebulabt -j 4
  stat -c '%n %s' "build/$profile/libnebulabt.a"
done
```

用 `python3 docs/performance/render.py` 从已保存的 results.json 重绘概览图。以上命令仅输出测量结果，不会覆盖存档。

Run `python3 docs/performance/render.py` to redraw the chart from the committed results.json. The benchmark commands print new results without overwriting the snapshot.
