# 开发参考 · Usage

[中文手册](zh-CN/README.md) · [English handbook](en/README.md) · [全部专题](README.md)

| 现在要做什么 | 中文 | English |
| --- | --- | --- |
| 编写动作 | [接口与黑板](zh-CN/tutorials/actions.md) | [Actions and ports](en/tutorials/actions.md) |
| 选择调度模型 | [并发选型](zh-CN/guides/choose.md) | [Concurrency](en/guides/choose.md) |
| 查询接口 | [API](zh-CN/reference/api.md) · [节点](zh-CN/reference/nodes.md) | [API](en/reference/api.md) · [Nodes](en/reference/nodes.md) |
| 排查错误 | [按症状排查](zh-CN/troubleshooting/README.md) | [Troubleshooting](en/troubleshooting/README.md) |

## 旧章节索引

旧手册按主题归档，保留迁移说明。当前接口以[公开头文件](../include/nebulabt/)为准。

### 概念、安装和首次运行

- <a id="1-核心概念"></a>[1. 核心概念](history/usage/basics.md#1-核心概念)
- <a id="2-安装与构建"></a>[2. 安装与构建](history/usage/basics.md#2-安装与构建)
- <a id="3-快速上手"></a>[3. 快速上手](history/usage/basics.md#3-快速上手)

### 动作、XML、提交和校验

- <a id="4-编写业务节点"></a>[4. 编写业务节点](history/usage/authoring.md#4-编写业务节点)
- <a id="5-编写行为树"></a>[5. 编写行为树](history/usage/authoring.md#5-编写行为树)
- <a id="6-提交任务"></a>[6. 提交任务](history/usage/authoring.md#6-提交任务)
- <a id="7-schema-参数校验"></a>[7. Schema 参数校验](history/usage/authoring.md#7-schema-参数校验)

### 排障、恢复、树包与测试

- <a id="8-观测与排障"></a>[8. 观测与排障](history/usage/operations.md#8-观测与排障)
- <a id="9-断点恢复"></a>[9. 断点恢复](history/usage/operations.md#9-断点恢复)
- <a id="10-树包与灰度"></a>[10. 树包与灰度](history/usage/operations.md#10-树包与灰度)
- <a id="11-树级测试"></a>[11. 树级测试](history/usage/operations.md#11-树级测试)

### 节点、线程、错误码与实践

- <a id="12-内置节点参考"></a>[12. 内置节点参考](history/usage/runtime.md#12-内置节点参考)
- <a id="13-线程模型"></a>[13. 线程模型](history/usage/runtime.md#13-线程模型)
- <a id="14-错误码约定"></a>[14. 错误码约定](history/usage/runtime.md#14-错误码约定)
- <a id="15-最佳实践与反模式"></a>[15. 最佳实践与反模式](history/usage/runtime.md#15-最佳实践与反模式)

### Agent、通用宿主与常见问题

- <a id="16-agent-骨架llm-提议守护裁决m8"></a>[16. Agent 骨架:LLM 提议,守护裁决(M8)](history/usage/extensions.md#16-agent-骨架llm-提议守护裁决m8)
- <a id="17-0-编译新增任务通用宿主参考-exampleszero_compile"></a>[17. 0 编译新增任务:通用宿主(参考 examples/zero_compile)](history/usage/extensions.md#17-0-编译新增任务通用宿主参考-exampleszero_compile)
- <a id="附常见问题"></a>[附:常见问题](history/usage/extensions.md#附常见问题)

### 设备状态、恢复、黑板与外部循环

- <a id="18-设备状态持久化操作与异步补偿"></a>[18. 设备状态、持久化操作与异步补偿](history/usage/integration.md#18-设备状态持久化操作与异步补偿)
- <a id="19-追踪恢复预演与回滚"></a>[19. 追踪、恢复预演与回滚](history/usage/integration.md#19-追踪恢复预演与回滚)
- <a id="20-跨任务黑板继承m9"></a>[20. 跨任务黑板继承(M9)](history/usage/integration.md#20-跨任务黑板继承m9)
- <a id="21-外部循环驱动qt-事件循环集成m9"></a>[21. 外部循环驱动:Qt 事件循环集成(M9)](history/usage/integration.md#21-外部循环驱动qt-事件循环集成m9)

### 生命周期、调度、事件和任务组

- <a id="lifecycle"></a><a id="任务生命周期诊断110"></a>[任务生命周期诊断（1.10）](history/usage/concurrency.md#任务生命周期诊断110)
- <a id="m03-executors"></a><a id="阻塞任务隔离111"></a>[阻塞任务隔离（1.11）](history/usage/concurrency.md#阻塞任务隔离111)
- <a id="m04-scheduling"></a><a id="多任务调度与阶段资源112"></a>[多任务调度与阶段资源（1.12）](history/usage/concurrency.md#多任务调度与阶段资源112)
- <a id="m05-events"></a>[M05 Events](history/usage/concurrency.md#m05-events)
- <a id="m06-task-groups"></a>[M06 Task Groups](history/usage/concurrency.md#m06-task-groups)
- <a id="m07-group-recovery"></a>[M07 Group Recovery](history/usage/concurrency.md#m07-group-recovery)

### Studio 与适配器

- <a id="m08-studio"></a>[M08 Studio](history/usage/studio.md#m08-studio)
- <a id="m085-诊断与性能对比"></a>[M08.5 诊断与性能对比](history/usage/studio.md#m085-诊断与性能对比)
- <a id="m084-工程工作区"></a>[M08.4 工程工作区](history/usage/studio.md#m084-工程工作区)
- <a id="m083-可视化调试"></a>[M08.3 可视化调试](history/usage/studio.md#m083-可视化调试)
- <a id="m081-live-studio"></a>[M08.1 Live Studio](history/usage/studio.md#m081-live-studio)
- <a id="m091-适配器"></a>[M09.1 适配器](history/usage/studio.md#m091-适配器)
