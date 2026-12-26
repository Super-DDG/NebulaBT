# NebulaBT 开发者文档

NebulaBT 是一个面向 C++17 应用的多任务编排与调度框架。本文档按开发任务组织，帮助你从第一次运行逐步进入生产接入、调度设计和框架内部开发。

> 主线文档使用 `zh-CN/` 和 `en/`。根目录专题文档只承载架构、集成和运维参考，不再作为入门入口。

## 选择阅读路径

| 你的目标 | 中文 | English |
| --- | --- | --- |
| 第一次使用 | [快速开始](zh-CN/getting-started/README.md) | [Getting started](en/getting-started/README.md) |
| 编写第一个动作 | [动作教程](zh-CN/tutorials/actions.md) | [Actions](en/tutorials/actions.md) |
| 处理异步、超时和取消 | [异步任务](zh-CN/tutorials/async.md) | [Async tasks](en/tutorials/async.md) |
| 编排多个任务和共享资源 | [调度教程](zh-CN/tutorials/scheduling.md) | [Scheduling](en/tutorials/scheduling.md) |
| 接入已有 C++ 工程 | [集成指南](zh-CN/guides/choose.md) | [Integration guide](en/guides/choose.md) |
| 使用 Studio 调试 | [Studio 手册](zh-CN/studio/README.md) | [Studio handbook](en/studio/README.md) |
| 查找 API 和节点 | [API 参考](zh-CN/reference/api.md) · [节点参考](zh-CN/reference/nodes.md) | [API](en/reference/api.md) · [Nodes](en/reference/nodes.md) |
| 排查运行问题 | [故障排查](zh-CN/troubleshooting/README.md) | [Troubleshooting](en/troubleshooting/README.md) |

## 专题参考

- [架构设计](architecture/DESIGN.md) 了解运行时边界、执行器、调度器和任务组。
- [业务集成](integration/EMBEDDED.md) 查看嵌入式、ROS 2、云服务和游戏循环接入方式。
- [部署与运维](operations/PROFILES.md) 查看构建档位、内存、覆盖率和基准测试。
- [Studio 运行时文档](studio/STUDIO.md) 了解连接、事件和离线诊断。
- [架构决策记录](architecture/adr/) 查看重要设计决策及其背景。
- [性能测试](performance/README.md) 查看可重复的测试方法、结果和原始数据。

## 示例和贡献

- [示例源码](../examples/README.md)
- [贡献指南](../CONTRIBUTING.md)
- [路线图](../ROADMAP.md)

文档中的代码片段应当与仓库中的示例保持一致。提交文档改动前，请运行 `python tests/test_guide.py build/sdk` 检查链接、示例和安装后的 SDK。

## 项目治理

- [API 稳定性与版本策略](API_STABILITY.md)
- [安全边界](SECURITY.md)
- [源码发布流程](RELEASE.md)
