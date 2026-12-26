# M09.1 适配器 SDK

适配器把驱动或服务的一组操作封装为可复用的行为树节点。宿主负责创建连接、配置工作线程和安装实例。XML 只引用节点名。Studio 仍然独立运行，无需链接设备 SDK。

## 运行双传感器示例

在项目根目录使用默认开发配置，无需硬件或网络服务。

```bash
cmake --preset dev
cmake --build --preset dev --target adapter_plugin
./build/dev/adapter_plugin
```

[完整示例](../../examples/adapter_plugin.cpp) 用同一个插件创建前后两个传感器。预期依次打印 Front 42 cm 和 Rear 37 cm。接入真实驱动时，把模拟读取替换为有超时的驱动调用。

```cpp
auto pool = std::make_shared<nebulabt::ThreadPoolExecutor>(1, 4);
nebulabt::Engine engine;
auto plugin = sensor(pool);  // 示例中的工厂函数
engine.installAdapter(plugin, "Front");
engine.installAdapter(plugin, "Rear");
```

```xml
<root BTCPP_format="4">
  <BehaviorTree ID="Scan">
    <Sequence><Front_Read/><Rear_Read/></Sequence>
  </BehaviorTree>
</root>
```

## 编写插件

包含 `<nebulabt/core/engine.hpp>` 并链接 `nebulabt::nebulabt`。构造 `AdapterPlugin{id, version, bind}`，在加载树前调用 `installAdapter`。

- 省略实例名时使用插件 ID。ID、实例名、局部名及拼接后的标签均需匹配 `[A-Za-z][A-Za-z0-9_]{0,79}`。版本为非空字符串，仅用于记录。不同版本可用不同实例名共存。
- 每次尝试安装都会在描述符校验后同步调用 bind。用 `b.instance()` 选择连接，按值复制实例名。不要保存 builder 或其成员的引用。需要长期使用的客户端应由动作持有，例如按值捕获 shared_ptr。
- 快速动作或异步回调使用 `b.action("Move", implementation)`。同一个实现对象可能服务多个任务，单次执行的状态放在 NebulaCtx 中。不同实例需要独立状态时，在 bind 内分别构造实现。
- 阻塞操作使用 `b.blocking(name, pool, work, ports, deadline)`。详见[执行器](../architecture/EXECUTORS.md)。截止时间默认零，表示不设限。取消是协作式的，超时不会强制中断驱动，也不会撤销外部操作。
- 安装成功返回 AdapterInfo。调用 `engine.adapters()` 可按实例名查看快照，nodes 保持声明顺序。启用 `StudioOptions::publish_action_models` 后，Studio 可发现已注册的动作标签和端口，默认关闭。

## 失败与边界

空插件、非法名称、重复实例或与已有节点重名会抛出 std::invalid_argument。bind 和 providedPorts 的异常向上传播。整组节点一起发布，失败后可以修正配置并重试。并发安装同名实例时只有一次能成功。回调可能在冲突检查之前执行，避免在回调内直接注册节点或产生外部副作用，这些操作不在回滚范围内。

本版本面向宿主显式链接的可信 C++ 插件。实例随引擎存活，不提供动态库扫描、热卸载或跨版本二进制兼容保证。升级时重新编译宿主与插件。

## 插件工程与目录

用 [nebula plugin](../architecture/PLUGIN_TOOLS.md) 生成可编译工程、检查清单依赖并向独立 Studio 提供节点定义。
