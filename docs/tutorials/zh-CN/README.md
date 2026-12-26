# 从一条巡检任务到一次故障回放

[开发手册](../../zh-CN/README.md) · [English](../en/README.md) · [中文首页](../../../README.zh-CN.md) · [示例索引](../../../examples/README.md) · [API 与概念参考](../../zh-CN/README.md) · [Studio 独立运行](../../../studio/README.md)

假设你在调试一条产线。工件到位后，相机会检查工件，再把编号交给包装工位。今天要解决三个问题。

1. 等不到传感器信号时，任务如何退出？
2. 两个工位使用不同的线程时，怎样传递工件编号？
3. 任务看上去没有进展时，如何查到真正的阻塞点？

下面的测试都在本机完成，不需要相机、控制器或云账号。前两个示例使用模拟动作。第三节的 Studio 回放使用另一组故意注入故障的订单数据。

## 1. 第一次运行

使用 Linux、Git、支持 C++17 的编译器、Make 和 CMake 3.21 以上版本。已在仓库根目录时跳过前两行。

```bash
git clone https://github.com/Super-DDG/NebulaBT.git
cd NebulaBT
cmake --preset release
cmake --build --preset release --target hello_tree inspection shift_handoff nebula -j 4
./build/release/examples/hello_tree/hello_tree
```

看到 `hello, nebula!`、`hello, world!` 和一段 JSON 即表示第一棵树跑通了。打开 [hello_tree/main.cpp](../../../examples/hello_tree/main.cpp)，从 main() 里的 XML 开始读。

```mermaid
flowchart TD
  A["Sequence · 按顺序执行"] --> B["Greet · 读取 user"]
  B --> C["ForEach · 取出下一个 symbol"]
  C -->|还有元素| D["FetchPrice · 发起异步请求"]
  D -->|done 写回 price| C
  C -->|遍历结束| E["Greet · 输出 world"]
```

**黑板**是任务内的键值表。代码把字符串写入 `spec.params["user"]`，XML 中的 `<Greet who="{user}"/>` 将它映射到输入端口 who。把 user 的值改成你的名字，重新构建 hello_tree，第一行问候就会改变。字面量 `who="world"` 不随它变化。

**异步动作**在 start 中发起工作并返回 RUNNING，完成时调用 done。示例用线程模拟远端响应。真实服务应管理线程生命周期，限制并发，并在取消时处理迟到的回调。参考[阻塞任务执行器](../../architecture/EXECUTORS.md)。

## 2. 复现超时，再让巡检通过

```bash
./build/release/inspection
```

![巡检时序，第一轮跨过 50 毫秒截止时间，第二轮在下次轮询时收到信号](../../images/inspection.svg)

[inspection.cpp](../../../examples/inspection.cpp) 使用虚拟时钟和宿主驱动模式。两轮都从同一份已解析模板创建独立任务。

| 观察到的输出 | 代码中发生了什么 |
| --- | --- |
| `first: TASK_TIMEOUT` | 第一轮没有收到 part.ready，advanceTime(50) 让虚拟时钟到达截止时间 |
| `second: SUCCESS` | 第二轮用 poll() 推进到等待节点，发布信号后再次调用 poll()，不需要真实睡眠 |

第一轮失败是测试的一部分。程序会核对两次结果，只有两次均符合预期才以 0 退出。这里的信号保存在引擎中，可能被后续任务看到。连续生产时，建议使用带关联 ID 的[事件或应答](../../architecture/EVENTS.md)，以免前一个工件的信号被下一个工件误用。

**试一试**。在第一轮调用 advanceTime(50) 之前先调用 `engine.publishSignal("part.ready", true);`。第一轮会变成 SUCCESS，示例会以 2 退出，因为它期待一次超时。还原改动后再继续。

### 交接给另一个工位

```bash
./build/release/shift_handoff
```

预期输出为 `P42: camera[1] -> packer[0]`。看[完整代码](../../../examples/shift_handoff.cpp)中这四行，它们决定了数据从哪里来、去哪儿。

```cpp
options.resource_workers["camera"] = 1;
inspect.params["part"] = "P42";
pack.inherit_blackboard_from = a.task.taskId();
auto b = pool.submitTemplate("stage", pack, 0, a.worker);
```

相机资源归 1 号单元，未配置的包装机归 0 号。两个动作都是模拟成功节点，示例实际验证的是资源路由和数据传递。最后一行的 0 是目标编号，a.worker 是读取快照的源编号。快照是副本，源端必须仍保留它。目标显式参数优先。不要把一次跨单元交接拆成需要同时持有两个不同归属资源的单个任务。[执行池规则](../../architecture/ENGINE_POOL.md)

<a id="studio"></a>

## 3. 在 Studio 中追踪等待链

```bash
./build/release/tools/nebula studio build/release/demo.html
```

用浏览器打开生成的 HTML。终端中的 Dispatch FAILED 是演示结局。文件包含九帧记录，可以离线查看。

![420 毫秒时 Inspect 等待相机，Pick 等待机械臂，Calibrate 等待信号](../../images/studio.png)

1. **找等待者**。在 420 ms 选中 Inspect。右侧显示它在等 camera。实线表示工作流依赖，橙色虚线指向阻塞者。
2. **追到源头**。顺着右侧等待链找到 Pick 和 Calibrate。切换到“资源”查看持有者。Calibrate 正在等待 arm.ready，单独重启 Inspect 无法让机械臂就绪。
3. **定位失败**。点“跳到失败”，确认 Dispatch 的 TASK_TIMEOUT。再点“回看这一帧”，查看截止时间前它还缺少哪个应答。

![最后一帧的 Dispatch 超时，右侧显示失败原因，下方时间线定位出错位置](../../images/failure.png)

在“事件”中核对关联 ID。超时只说明截止时没有得到预期结果。若操作会扣款或驱动设备，重试前应先核对外部结果，或复用业务幂等键。

### 编辑自己的行为树

点击顶部“行为树编辑”。左侧选择节点，中间画布调整结构，右侧检查 XML 和端口。先导出副本，再把 XML 加载到注册了对应动作的宿主里验证。离线修改不会自动替换设备上正在执行的任务。

![编辑器的节点库、画布、XML 和端口检查区域](../../images/editor.png)

### 改为实时连接

在默认 Full 构建下，可运行下面两行，保持终端打开。

```bash
cmake --build --preset release --target studio_host -j 4
./build/release/studio_host
```

- **本机**。打开程序打印的完整私有 URL，即可看到 Conveyor 和 Inspection。回车会重启监控并更新链接，输入 EOF 退出。
- **跨机器**。把 [studio/](../../../studio/) 整个目录复制到开发电脑，在其父目录运行 `python3 studio/start.py`。填写 SSH 目标并粘贴设备打印的链接。详见[连接说明](../../../studio/README.md)。
- **自己的程序**。创建 Engine 后调用一次 `std::cout << engine.enableStudio() << std::endl;`，让引擎保持运行。默认监听回环地址的 8765 端口。不要把含凭据的链接贴到工单或公开日志中。

<a id="install"></a>

## 4. 把 NebulaBT 接入自己的 CMake 工程

下面的命令从仓库根目录执行。安装前先构建全部默认目标，避免缺少待安装的工具或库。

```bash
cmake --build --preset release -j 4
cmake --install build/release --prefix "$PWD/build/sdk"
mkdir -p build/my_app
```

在 `build/my_app/CMakeLists.txt` 中写入以下内容。

```cmake
cmake_minimum_required(VERSION 3.21)
project(my_app LANGUAGES CXX)
find_package(nebulabt CONFIG REQUIRED)
add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE nebulabt::nebulabt)
```

先复用已经验证的巡检源码，确认集成正常后再替换业务节点。

```bash
cp examples/inspection.cpp build/my_app/main.cpp
cmake -S build/my_app -B build/my_app/out -DCMAKE_PREFIX_PATH="$PWD/build/sdk"
cmake --build build/my_app/out
./build/my_app/out/my_app
```

## 5. 排障速查

| 现象 | 首先检查 |
| --- | --- |
| CMake 找不到预设 | 从仓库根目录执行，确认 CMake ≥ 3.21 |
| 找不到 nebulabtConfig.cmake | CMAKE_PREFIX_PATH 应指向安装前缀，即上例的 build/sdk |
| 任务刚提交就没有句柄 | 读取 task.error()，检查动作注册名、端口、资源和容量 |
| 等待不结束 | 查看 task.snapshot() 的 wait_reason。外部循环模式还要持续 poll()，不要阻塞驱动线程 |
| Studio 连接失败 | 检查进程、最新会话链接、端口占用及[构建档位](../../operations/PROFILES.md)。Core 不提供实时服务 |
| 想重启后继续执行 | 先设计可持久化的检查点和外部幂等机制，再阅读[任务组恢复](../../architecture/GROUP_RECOVERY.md) |

下一步可从[示例库](../../../examples/README.md)选择与业务最接近的项目，或查阅[详细使用手册](../../zh-CN/README.md)。
