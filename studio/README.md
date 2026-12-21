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
- Linux 或 macOS 可直接输入 `robot@192.168.1.101` 或 SSH 别名，并粘贴设备输出的原始链接。默认端口为 8765，Studio 从链接读取。需要本机安装 OpenSSH，已验证设备主机密钥，已配置非交互式密钥登录，且设备允许 SSH 转发。自定义 SSH 端口可通过本机 SSH 配置中的别名指定。每个标签页独立连接，关闭监控后自动释放连接。
- Windows 或需手动转发时，设备地址留空，在开发电脑上建立 SSH 隧道。下面的例子将本机端口 18765 转发到机器人上的默认端口 8765。

```sh
ssh -N -L 127.0.0.1:18765:127.0.0.1:8765 user@device
```

将 user@device 换成自己的设备账号和地址。保持隧道运行，粘贴设备输出的原始链接，转发端口填 18765。第二台设备可用 18766。每次连接打开一个标签页。

会话链接可访问任务数据，请避免分享或写入公共日志。引擎链接只保存在启动器内存中。浏览器历史记录中包含本机临时访问地址，请在可信电脑上使用。最多保留 64 个会话，闲置一小时后失效。连接中断后浏览器会重试，设备进程重启后需粘贴新链接。只读 HTTP/SSE 通过 SSH 到达设备回环地址，不需要公开 8765 端口。当前未使用 WebSocket。离线编辑不会改动设备任务。

## 设备端精简构建

从仓库根目录执行以下命令，关闭网页嵌入和 CLI，保留数据服务。

```sh
cmake -S . -B build/device -DNEBULABT_EMBED_STUDIO_UI=OFF -DNEBULABT_BUILD_TOOLS=OFF
cmake --build build/device --target studio_host -j4
./build/device/studio_host
```

精简模式下会话链接用于粘贴到 Studio，直接浏览会返回 404。默认构建仍可直接打开链接。设备不需要安装 Python。完全不需要网络监控时使用 `-DNEBULABT_WITH_STUDIO=OFF`。

## M08.2 行为树画布

打开 `studio.html`，选择“行为树编辑”。初始示例包含检查状态、发送命令、等待确认三个节点。可以先尝试把第三步改成带超时的等待。

1. 点击根节点 Sequence，在左侧搜索 Timeout 并点击添加。
2. 从 Timeout 底部圆点拖到 WaitForAck 卡片。WaitForAck 会成为 Timeout 的子节点。反向连线形成环时，编辑器会拒绝操作。
3. 选择 Timeout，把右侧 msec 改为 3000，点击“应用标签和属性”。检查右侧 XML 中 SendCommand 仍在 Timeout 前面。
4. 导出 XML，在目标环境用 `nebula validate tree.xml` 检查，并用业务宿主验证自定义节点。

| 操作 | 用法 |
| --- | --- |
| 浏览 | 滚轮以指针为中心缩放，拖动空白区域平移，点击右下角缩略图定位，按 F 适配 |
| 移动 | 拖动卡片只改变布局。点击“自动布局”恢复按执行顺序排列 |
| 改变执行顺序 | 选中子节点后点击“上移”或“下移” |
| 改变所属父节点 | 从新父节点底部圆点拖到目标卡片，子树追加为最后一个子节点 |
| 多选 | Shift 拖动空白区域框选，Shift 点击增减选择，可一起拖动或按 Delete 删除 |
| 折叠 | 点击卡片右上角的减号隐藏后代，再点加号展开 |
| 复制子树 | Ctrl+C 后选中目标父节点并按 Ctrl+V。父子同时选中时只复制一份 |
| 撤销与重做 | Ctrl+Z、Ctrl+Shift+Z 或 Ctrl+Y。最多保留 60 步，重新编辑会清空重做历史 |

macOS 可用 Command 替代 Ctrl。输入框使用浏览器原生快捷键。复制缓冲区仅在当前页面内有效。
坐标、折叠和选择状态只用于当前视图，修改 XML 或切换树会重置布局，导出文件只保存行为树。
关闭或刷新前请导出修改。实时监控连接不会将编辑结果部署到设备。
