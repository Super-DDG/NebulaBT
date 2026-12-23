# 按症状排查

[手册目录](../README.md) · [English](../../en/troubleshooting/README.md)

先判断问题发生在提交前、运行中还是设备端。不要只看最后一行日志。

| 现象 | 首先检查 | 下一步 |
| --- | --- | --- |
| CMake 找不到 nebulabtConfig.cmake | 安装是否完成 | CMAKE_PREFIX_PATH 指向安装前缀 build/sdk，重新配置练习项目 |
| 加载 XML 时提示 cannot make absolute path | 当前目录和文件名 | 从 build/learning 运行 label，给文件名加 `./` 或提供绝对路径 |
| 句柄无效 | `task.error()` | 检查标签注册、端口、schema、资源声明和活动 ID |
| Queued 不结束 | `engine.resourceSnapshot()` | 检查资源持有者、运行上限和交接确认 |
| Running 不结束 | `task.snapshot()` 的 wait_reason | 看信号名、事件关联 ID、外部 poll 和回调是否遗漏 |
| TASK_TIMEOUT | `task.failures()` 和时间线 | 排除调度线程阻塞，再核对设备是否已经执行 |
| NODE_FAILURE / ACTION_EXCEPTION | 动作返回值和异常 | 返回 FAILURE 前用 ctx.fail 补充业务原因 |
| PORT_OUTPUT_ERROR | 端口方向、映射和类型 | 用 [Label](../tutorials/actions.md) 对照声明和写入类型 |
| COMPENSATION_FAILED | `task.journal()` | 核对每一步外部结果，勿直接重跑整组 |
| Studio 连接失败 | [连接排查](../studio/README.md) | 检查构建档位和会话是否刷新 |

提交问题时附最小 XML、构建档位、线程模式和预期状态，删除会话凭据及敏感黑板字段。

---

← [XML 节点与端口](../reference/nodes.md)
