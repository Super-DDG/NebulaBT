# 历史手册 · Studio 与适配器

[返回索引](../../USAGE.md) · [当前开发手册](../../zh-CN/README.md)

> 此页保留早期版本示例和迁移记录。当前用法请优先查阅开发手册。

## M08 Studio

执行 `nebula studio demo.html`，直接在浏览器打开。无需启动服务。
默认停在第 420 毫秒。Inspect 等待相机，Pick 预留了相机，但仍需要
Calibrate 持有的机械臂。点击右侧持有者可追到 arm.ready 信号。

点击“跳到失败”，再点“回看这一帧”，查看 Dispatch 超时前的回执等待。
在“事件”中通过同一 ID 对照命令和回执。窗口中没有回执不能单独证明命令失败。
时间线按采样帧回放，可能错过短暂状态。“指标”支持导出 CSV。

接入业务时包含 nebulabt/core/studio.hpp，在引擎外部的单一宿主线程周期性调用。

```cpp
nebulabt::StudioRecorder studio(120);
// 每次采样复用同一个 recorder
studio.capture(engine, {{"delivery", groupHandle}}, {retainedTask}, true);
studio.write("run.json");
```

通过 `nebula studio report.html run.json` 生成报告，也可在页面打开 JSON。
支持文件选择 API 的 Chromium 浏览器可以点击“跟踪文件”，每秒读取一次更新。
最后一个参数开启行为树详情，运行任务共用一次调度检查，默认等待上限 150 毫秒。
手动轮询模式和低延迟场景请用默认 false。每帧最多导出每任务 64 条近期日志和
128 条事件头。任务标识、节点名、主题和关联 ID 仍需按业务要求处理。

“行为树编辑”支持导入 XML、缩放平移、框选、折叠、节点属性表单、撤销和重做。
拖动卡片只改变布局，从父节点底部圆点拖到子节点才修改树结构。[画布操作示例](../../../studio/README.md)
编辑的是独立文档，修改后务必导出。页面只做基础结构检查，
导出后使用 `nebula validate tree.xml` 及业务宿主验证自定义节点。
详见[完整接入示例](../../STUDIO.md)。

## M08.5 诊断与性能对比

在“运行诊断”→“诊断”查看等待环、高频尝试、异常记录、节点排行和执行甘特图。可加载基线、导出诊断报告，也可由宿主显式发布业务节点模型。见[操作指南和采样限制](../../../studio/README.md)。

## M08.4 工程工作区

选择“行为树编辑”→“工程”，使用双任务模板，导入节点模型，编辑多个 XML 并导出任务组。详见[工程与 DAG 使用说明](../../../studio/README.md)。

## M08.3 可视化调试

编辑器的离线调试支持模拟动作、条件断点和回退。监控与回放中的观察断点只冻结画面，设备继续运行。详见[调试示例与支持范围](../../../studio/README.md)。

## M08.1 Live Studio

Linux 应用在主线程创建引擎后开启只读监控，之后照常启动业务程序即可。

```cpp
nebulabt::Engine engine;
std::cout << engine.enableStudio() << std::endl;
```

打开打印的完整链接。默认监听 `127.0.0.1:8765`，一个引擎的所有活动任务共用一个端口。
链接包含随机会话路径，请勿写入共享日志。示例可直接运行 `./build/dev/studio_host`。

不调用就不会启动监听或监控线程。重复调用返回原链接。端口冲突会抛出
`std::system_error`，可在程序中捕获后继续业务，或用 `engine.enableStudio(0)` 自动选端口。
在宿主线程调用 `engine.disableStudio()` 释放端口，引擎析构时也会自动停止。
嵌入式精简构建可设 `-DNEBULABT_WITH_STUDIO=OFF`。本模式只采样当前活动任务，
不自动保留已结束的任务、任务组依赖或黑板字段。需要这些数据时使用下方录制接口。

### 可选的 Python 桥接模式

构建工具后，在 Linux 或 macOS 上运行以下命令。实时查看服务使用 Python 3 标准库。

```sh
./build/dev/tools/nebula-live --demo
```

打开终端打印的网址，选择“黑板”，观察传送带位置和工件编号。点击星号置顶字段，
开启“只看变化”过滤未变化的字段。“暂停画面”只冻结视图，业务仍在运行。
拖动时间线也会暂停画面。“回到实时”跳到最新帧。按 Ctrl+C 停止服务。
离线示例可用 `nebula studio board.html --sample` 生成。

业务接入时给任务设置稳定、唯一的 task_id。以下示例只允许查看 Conveyor 的两个根黑板键。

```cpp
nebulabt::StudioOptions options;
options.blackboard_keys["Conveyor"] = {"station", "reading"};
nebulabt::StudioRecorder recorder(60, options);
// 在独立宿主线程中周期调用以下两行
recorder.capture(engine, {}, {task}, true);
recorder.stream(std::cout);
```

以 `./your_host | nebula-live` 启动。标准输出只写采样数据，普通日志走标准错误。
管道可能阻塞，避免从调度回调或实时控制线程写入。请在宿主中处理管道关闭和 SIGPIPE。
每条记录上限 1 MiB，服务保留最近 120 帧且总量不超过 16 MiB。断线重连仅限
同一次服务会话，重启服务后需要打开新网址。只支持本机只读查看，不向设备下发命令。

黑板默认关闭，按任务和键名精确选择。允许某个 JSON 根键意味着导出它的整棵子树。
单值默认限制为序列化后 4096 字节，超限和不支持的值会标注。浏览器导出时可排除
黑板数据。原始管道和 C++ 报告仍包含已选字段，请勿采集敏感内容。
手动循环模式下仅采集非终态任务的基础信息。详见[协议和完整示例](../../STUDIO_LIVE.md)。

## M09.1 适配器

参见[适配器 SDK](../../ADAPTERS.md)，通过 installAdapter 安装多个设备或服务实例。
