# 18 · Studio 使用手册

[手册目录](../README.md) · [English](../../en/studio/README.md)

| 想做什么 | 从哪里开始 | 成功标志 |
| --- | --- | --- |
| 没有硬件，先体验 | [故障回放](replay.md) | 在 420 ms 找到 arm.ready |
| 连接自己的程序或多台设备 | 下方的连接步骤 | 看到“已连接”和任务名称 |
| 编写 XML、导入插件、管理工程 | [编辑器](editor.md) | 能导出 XML 或任务组 |
| 验证异常分支 | [离线调试](debug.md) | 在 125 ms 命中断点 |
| 检查黑板、记录与回放 | [监控与诊断](replay.md) | 能冻结一个采样帧并回到实时 |

## 启动与本机连接

设备端用 Linux 的 Full 构建。自己的程序只需在创建 Engine 后调用一次 `std::cout << engine.enableStudio() << std::endl;` 并保持进程运行。也可以从[构建好的仓库](../getting-started/README.md)启动示例。

```bash
./build/release/studio_host
```

保持终端打开。直接在本机浏览器打开打印的完整私有链接。出现 Conveyor 和 Inspection 后，回车可重启监控并生成新链接，Ctrl+D 退出示例。

## 在另一台电脑独立运行

复制整个 [studio 目录](../../../studio/)到工作站。从其父目录启动，Python 只需装在工作站。只做离线编辑时可直接打开 studio.html。

```bash
python3 studio/start.py
```

![连接页中的 SSH 目标、会话链接和本地端口](../../images/studio/connect.png)

1. 本机连接留空设备地址。远程设备填写 SSH 别名或 `robot@192.168.1.101`。自动转发要求 Linux/macOS 工作站已验证主机密钥并可非交互登录，设备允许转发。
2. 粘贴程序打印的完整会话链接，自动转发时不填手动端口。选择“打开实时监控”。每台设备使用独立标签页，关闭监控不会终止任务。
3. 手动转发或 Windows 工作站可在下面的命令中替换 user 和 device 并保持隧道打开。此时设备地址留空，填原始链接和本地端口 18765。第二台设备改用 18766。

```bash
ssh -N -L 127.0.0.1:18765:127.0.0.1:8765 user@device
```

## 连接失败时按顺序检查

- **404**。Lite 默认没有内嵌页面。把链接粘到独立 Studio。Core 默认没有实时服务。参见[构建档位](../../operations/PROFILES.md)。
- **会话无效**。检查宿主是否重启，重新粘贴最新完整链接。它相当于访问凭据，不要贴进公开日志。
- **端口被占用**。运行时端口默认 8765。第二个引擎可用 `enableStudio(0)` 自动选择。端口变更前先 disableStudio。
- **看不到短任务**。采样可能错过任务，考虑保留句柄并使用 [StudioRecorder](../../studio/STUDIO_LIVE.md)。无需对外开放设备端口。

---

← [14–17 · 三个任务共用一台相机](../tutorials/scheduling.md) · [从画布导出可复用工程](editor.md) →
