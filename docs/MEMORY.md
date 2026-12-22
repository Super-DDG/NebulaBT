# M10.2 · 运行时内存测量

## 复现

在 Linux 仓库根目录运行。每组启动独立进程，避免上一组的分配器缓存影响下一组。只测一组时可以直接运行基准程序。

```bash
cmake --preset release
cmake --build --preset release --target nebulabt_memory_bench -j 3
./build/release/benchmarks/nebulabt_memory_bench 1000 base
python3 benchmarks/memory_matrix.py build/release/benchmarks/nebulabt_memory_bench --repeat 3 > memory.jsonl
```

完整的三档测试会从各档安装包重新编译同一个测量程序。需要 Linux 的 /proc/self/smaps_rollup、Python 3、CMake 和 strip。

```bash
NEBULABT_MEMORY_REPORT="$PWD/build/profiles.jsonl" python3 tests/test_profiles.py
```

GitHub Actions 的 build-profiles 作业使用 MinSizeRel，生成名为 runtime-memory 的构件，其中 memory.jsonl 包含三档共 24 条记录。可执行文件体积另见[构建档位](PROFILES.md)。

## 如何读结果

使用虚拟时钟和宿主循环，每棵树只有一个返回 RUNNING 的 Hold 动作，没有设备连接、后台工作池或模拟业务负载。所有任务必须进入运行态并成功取消，否则程序失败。Studio 服务未启动。基准将每个场景的阶段快照写在同一行。

| 字段 | 采样点 |
| --- | --- |
| process | 进程完成采样器预热，尚未创建引擎 |
| idle | 已创建引擎并注册 Hold，尚未提交任务 |
| active | 全部任务已运行，持有句柄 |
| terminal | 全部取消并退出活动集合，仍持有句柄，可查询日志与黑板 |
| released | 已释放所有句柄和容器，引擎仍存活 |
| trimmed | 已把保留快照上限调为 0 |
| destroyed | 引擎析构后 |

- rss_kib 来自 smaps_rollup 的 Rss，包含共享页。peak_rss_kib 单独记录 getrusage 的 ru_maxrss。二者来自不同内核计数器，采样精度可能不同。不要用二者之差计算释放量。
- heap_bytes 为 glibc 2.33+ 的 mallinfo2 所报 uordblks 与 hblkhd 之和，其他环境为 null。它只用于估算，受线程 arena、分配器缓存及 mmap 影响。已释放的页可能留给进程复用，RSS 不一定立即下降。
- 脚本额外计算 active_delta_heap_bytes、active_delta_rss_kib，即 active 减 idle。用增量除以任务数可估算平均成本。单任务数字容易受到首次分配影响。

| 场景 | 数量 | 与基线的差异 |
| --- | ---: | --- |
| base | 1、100、1,000、10,000 | 不保留终态快照 |
| blackboard | 1,000 | 每任务追加 4 KiB 字符串 |
| timer | 1,000 | 每任务追加一个 60 秒超时定时器 |
| trace | 1,000 | 启用节点状态追踪，首个任务日志事件数见 first_task_active_events |
| retention | 64 | 每任务 64 KiB 字符串，最多保留 64 份终态快照 |

后三个千任务场景与相同数量的 base 相减，可估算额外开销。trace 包含状态追踪及新增日志，无法单独归因于日志容器。所有结果都与树结构、注册节点数量、工具链及分配器相关。

## 运行时变化与迁移

1. 创建或校验树后释放本次解析器文档，包括解析失败的路径。每次提交必须在本次 XML 中定义引用的子树，或显式 include 对应文件。不要依赖先前 validate、提交或树包加载的副作用。
2. 每棵树只保留自身及各层子树使用的节点定义。工厂中完整的注册表继续供后续提交和 Studio 发现使用。本阶段仍会在解析时短暂创建完整副本。
3. 调低 max_retained_blackboards 立即按完成顺序淘汰最旧的快照，调至 0 清空。重新提高上限不会恢复已淘汰的历史。已经继承的数据以及调用方持有的 TaskHandle 不受影响。

## 本地复测记录

Linux x86_64、GCC 14.2、glibc 2.41、Full Debug，使用同一基准程序分别链接 M10.1（204cce6）和本阶段的库。10,000 个 base 任务，每版独立进程运行三次，取中位数。单位为 MiB（1 MiB = 1,048,576 字节），表内为进程总量。

| 指标 | M10.1 | M10.2 |
| --- | ---: | ---: |
| idle 分配器占用 | 0.16 | 0.16 |
| active 分配器占用 | 642.16 | 78.04 |
| released 分配器占用 | 88.19 | 0.30 |
| active RSS | 647.28 | 83.18 |

扣除 idle 后，平均每任务增量从 65.74 KiB 降至 7.97 KiB。新版本 released RSS 仍约为 84 MiB。容量规划应结合实际树形、峰值与 RSS 复测，不能把此处的分配器降幅直接套用到设备内存预算。
