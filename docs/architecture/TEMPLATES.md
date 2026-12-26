# M10.3 · 重复任务的命名模板

适合频繁创建同一行为树、每次只改变业务参数的场景。先注册动作，再在启动或配置更新时准备模板。

```cpp
#include <nebulabt/core/engine.hpp>

int main() {
  nebulabt::Engine engine;
  engine.prepareTemplate("inspect", R"(
    <root BTCPP_format="4" main_tree_to_execute="Main">
      <BehaviorTree ID="Main"><AlwaysSuccess/></BehaviorTree>
    </root>)");

  nebulabt::TaskSpec spec;
  spec.params["station"] = "A3";
  auto task = engine.submitTemplate("inspect", spec);
  engine.removeTemplate("inspect");
  return task && task.wait() == nebulabt::TaskState::Succeeded ? 0 : 1;
}
```

## 生命周期

- 每个 Engine 按名称保存已解析的 XML 和 include 文档。多个行为树请显式指定 main_tree_to_execute。文件变更后重新调用 prepareTemplate 才会生效。
- 准备阶段先构造一棵临时树检查端口和子树，随后销毁，不执行 tick。名称为空、解析或构造失败会抛出异常，原定义仍可用。提交时仍执行 TaskSpec 校验，失败返回无效句柄。
- 模板替换、删除和实例创建由同一把锁串行化。已经创建的实例继续使用自己的节点、黑板和节点定义。注册的 NebulaAction 服务对象仍按原有机制共享，请将每次调用的状态放在任务上下文中。
- 每个名称保留一份解析结果，直到替换、删除或引擎销毁。建议使用固定业务名称，避免按请求 ID 注册。删除不存在的模板返回 false。
- 普通 submitFromText、文件、树包和任务组路径保持原行为。本接口没有持久化模板，也没有复用运行中的节点实例。

## 复现延迟基准

```bash
cmake --preset release
cmake --build --preset release --target nebulabt_templates_bench nebulabt_templates -j 4
ctest --test-dir build/release -R nebulabt_templates --output-on-failure
./build/release/benchmarks/nebulabt_templates_bench
```

同一引擎开启后台调度，关闭日志输出和终态黑板保留。四节点树两条提交路径各预热 100 次，再各测 5,000 次，每轮交换顺序，单次等待任务完成后才提交下一次。JSON 单独列出准备耗时 prepare_us。其余指标以调用提交接口前为起点，单位为微秒，报告 P50、P95 和 P99。

| 字段 | 终点 |
| --- | --- |
| submit_us | 提交接口返回 |
| first_action_us | 首个动作进入 start |
| completed_us | 等待成功返回 |

后台线程可能在提交返回前就执行动作。首动作延迟包含创建和排队，不能直接当作调度队列等待时间。CI 要求本轮模板提交 P50 低于普通 XML 提交 P50。尾延迟仅供观察。这组测量不代表重载吞吐量或实时上界。
