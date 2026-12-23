# NebulaBT 文档 · Documentation

**[中文开发手册](zh-CN/README.md)　·　[English handbook](en/README.md)**

第一次使用？先运行一个本地示例，再写自己的动作。已有项目可以直接按问题查找。

New here? Run a local example, then write an action. For existing projects, start with the question you need to answer.

| 任务 / Goal | 中文 | English |
| --- | --- | --- |
| Build and install | [编译与安装 SDK](zh-CN/getting-started/README.md) | [Install the SDK](en/getting-started/README.md) |
| First action | [给工件生成检验单](zh-CN/tutorials/actions.md) | [Create a ticket](en/tutorials/actions.md) |
| Async I/O | [传感器回调、超时与取消](zh-CN/tutorials/async.md) | [Callbacks and cancellation](en/tutorials/async.md) |
| Scheduling | [三任务共享相机](zh-CN/tutorials/scheduling.md) | [Share a camera](en/tutorials/scheduling.md) |
| Design choice | [并发模型如何选](zh-CN/guides/choose.md) | [Choose a concurrency model](en/guides/choose.md) |
| Studio | [连接、编辑、仿真、回放](zh-CN/studio/README.md) | [Connect, edit, simulate, replay](en/studio/README.md) |
| API and XML | [C++ API](zh-CN/reference/api.md) · [节点](zh-CN/reference/nodes.md) | [C++ API](en/reference/api.md) · [Nodes](en/reference/nodes.md) |
| Troubleshooting | [按症状排查](zh-CN/troubleshooting/README.md) | [Diagnose by symptom](en/troubleshooting/README.md) |

[示例源码 / Examples](../examples/README.md) · [旧章节索引 / Legacy index](USAGE.md) · [版本记录 / Releases](../CHANGELOG.md)

## 深入阅读 · Technical notes

以下专题保留原始语言和稳定路径。下表中的调度策略讨论谁先使用资源，背压讨论系统满载时怎样限制新工作。

These detailed notes retain their original languages and links. Scheduling covers access order. Backpressure covers overload and submission limits.

| 问题 / Topic | 阅读顺序 / Guides |
| --- | --- |
| 编写行为树 / Authoring | [节点与黑板](USAGE.md) · [Templates](TEMPLATES.md) · [Events](EVENTS.md) · [Plugins](PLUGIN_TOOLS.md) |
| 调度 / Scheduling | [Lifecycle](LIFECYCLE.md) · [Resources](SCHEDULING.md) · [Backpressure](SCHEDULER.md) · [Executors](EXECUTORS.md) · [EnginePool](ENGINE_POOL.md) |
| 多任务 / Workflows | [Task groups](TASK_GROUPS.md) · [Recovery](GROUP_RECOVERY.md) |
| 诊断 / Diagnostics | [Studio](STUDIO.md) · [Live](STUDIO_LIVE.md) · [SSH](../studio/README.md) |
| 业务接入 / Integration | [Adapters](ADAPTERS.md) · [ROS 2](ROS2.md) · [Embedded](EMBEDDED.md) · [Cloud](CLOUD.md) · [Game loop](GAME_LOOP.md) |
| 部署 / Deployment | [Profiles](PROFILES.md) · [Memory](MEMORY.md) · [Benchmarks](benchmarks.md) |

## 框架开发 · Internals

[中文架构图](DESIGN.md) · [Runtime architecture](../ARCHITECTURE.md) · [Design decisions](adr/) · [Coverage](coverage.md) · [Contributing](../CONTRIBUTING.md) · [Roadmap](../ROADMAP.md)
