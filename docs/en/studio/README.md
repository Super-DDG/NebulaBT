# 18 · Studio handbook

[Handbook](../README.md) · [简体中文](../../zh-CN/studio/README.md)

| Goal | Start here | Check |
| --- | --- | --- |
| Try without hardware | [Failure replay](replay.md) | Find arm.ready at 420 ms |
| Connect applications or multiple devices | Steps below | Connected status and task names |
| Create XML, import plugins and manage projects | [Editor](editor.md) | Export XML or a task group |
| Check failure branches | [Offline debugger](debug.md) | Hit a breakpoint at 125 ms |
| Inspect blackboard data and recordings | [Monitoring and replay](replay.md) | Freeze a sample and return to live |

## Start locally

Use a Full Linux build on the device. In an application, call `std::cout << engine.enableStudio() << std::endl;` once after creating the engine and keep it alive. Alternatively run this sample from the [built checkout](../getting-started/README.md).

```bash
./build/release/studio_host
```

Leave the terminal open. Open the printed private URL locally. Look for Conveyor and Inspection. Enter restarts monitoring with a new link. Ctrl+D exits the example.

## Run independently on a workstation

Copy the entire [studio folder](../../../studio/) and run from its parent directory. Only the workstation needs Python. Open studio.html directly for offline editing.

```bash
python3 studio/start.py
```

![SSH destination, session URL and local port](../../images/studio/connect.png)

1. Leave the device field empty for local connections. For remote devices enter an SSH alias or `robot@192.168.1.101`. Automatic forwarding requires Linux/macOS, a verified host key, noninteractive SSH login and forwarding permission.
2. Paste the complete session URL. Leave the manual port blank for automatic forwarding. Select **打开实时监控** (open live monitor). Each device gets its own tab. Closing a tab leaves the task running.
3. For manual forwarding or Windows, replace user and device below and keep the tunnel open. Leave the device field empty, paste the original URL and enter 18765 as the local port. Choose 18766 for a second device.

```bash
ssh -N -L 127.0.0.1:18765:127.0.0.1:8765 user@device
```

## Troubleshoot in order

- **404**. Lite omits the embedded page by default. Paste the link in standalone Studio. Core omits live serving. See [profiles](../../operations/PROFILES.md).
- **会话无效** (invalid session). After a host restart paste the latest complete URL. Treat it as a credential and omit it from shared logs.
- **Port busy**. Default 8765. A second engine can call `enableStudio(0)` for a free port. Disable Studio before changing ports.
- **Missing brief tasks**. Sampling can miss them. Retain handles with [StudioRecorder](../../studio/STUDIO_LIVE.md). Keep the device listener on loopback.

---

← [14–17 · Share one camera among three tasks](../tutorials/scheduling.md) · [Export a reusable project from the canvas](editor.md) →
