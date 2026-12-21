# NebulaBT Studio

直接复制整个 `studio/` 目录到开发电脑。需要 Python 3.9+ 和浏览器，启动器只用 Python 标准库。无需编译 NebulaBT。

```sh
python3 studio/start.py
```

Windows 可用 `py -3 studio/start.py`。启动器会尝试打开浏览器，也可以打开终端打印的本机地址。按 Ctrl+C 关闭启动器。双击 `studio.html` 可直接离线编辑和回放。

## 连接设备

在 Linux 业务程序中调用一次以下代码，随后按原来的方式运行任务。

```cpp
nebulabt::Engine engine;
std::cout << engine.enableStudio() << std::endl;
```

- 本机调试时粘贴业务程序输出的完整会话链接，转发端口留空，点击“打开实时监控”。
- 跨机器时在开发电脑上建立 SSH 隧道。下面的例子将本机端口 18765 转发到机器人上的默认端口 8765。

```sh
ssh -N -L 127.0.0.1:18765:127.0.0.1:8765 user@device
```

将 user@device 换成自己的设备账号和地址。保持隧道运行，粘贴设备输出的原始链接，转发端口填 18765。第二台设备可用 18766。每次连接打开一个标签页。

会话链接可访问任务数据，请避免分享或写入公共日志。监控地址会进入浏览器历史记录，请在可信电脑上使用。连接中断后浏览器会重试，设备进程重启后需粘贴新链接。只读 HTTP/SSE 仅连接回环地址，尚不支持直接输入远程 IP 或 WebSocket。离线编辑不会改动设备任务。

## 设备端精简构建

从仓库根目录执行以下命令，关闭网页嵌入和 CLI，保留数据服务。

```sh
cmake -S . -B build/device -DNEBULABT_EMBED_STUDIO_UI=OFF -DNEBULABT_BUILD_TOOLS=OFF
cmake --build build/device --target studio_host -j4
./build/device/studio_host
```

精简模式下会话链接用于粘贴到 Studio，直接浏览会返回 404。默认构建仍可直接打开链接。设备不需要安装 Python。完全不需要网络监控时使用 `-DNEBULABT_WITH_STUDIO=OFF`。
