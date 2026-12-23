# 历史手册 · 概念、安装和首次运行

[返回索引](../../USAGE.md) · [当前开发手册](../../zh-CN/README.md)

> 此页保留早期版本示例和迁移记录。当前用法请优先查阅开发手册。

## 1. 核心概念

| 概念 | 是什么 | 类比 |
|---|---|---|
| **行为树(XML)** | 业务流程的声明式描述;节点返回 SUCCESS/FAILURE/RUNNING | "业务流程图"本身 |
| **NebulaAction** | 你写的业务节点:一段异步/同步业务逻辑 | 流程图里的一个步骤 |
| **Engine** | 引擎:注册节点、加载树包、提交任务、事件驱动调度 | 运行时 |
| **Task** | 一次任务执行:一棵树 + 一份黑板;有生命周期 | 一张订单的处理过程 |
| **Blackboard(黑板)** | 任务级共享数据;端口通过 `{key}` 读写 | 订单上下文 |
| **Journal** | 任务事件日志(提交/启动/检查点/终态);观测与恢复的数据源 | 流水 |
| **Checkpoint** | 断点恢复原语:子树完成后拍黑板快照入 journal | 业务安全点 |
| **Tree Pack** | 树 + schema + 默认策略的带版本打包资产 | 一个服务版本 |
| **explain()** | 整棵树的执行报告:每节点状态/耗时/尝试次数/失败原因 | "这单为什么走了这条路" |

一句话心智模型:**你写"一段段业务逻辑"(节点)和"一张流程图"(树),引擎负责驱动、超时、取消、记录、恢复、灰度。**

---

## 2. 安装与构建

### 依赖

- C++17 编译器(GCC ≥ 9 / Clang ≥ 8;**仅 Linux/POSIX**,Windows 暂不支持)
- CMake ≥ 3.16.3，使用预设时需要 3.21+
- BehaviorTree.CPP 4.11(**随库 vendored** 于 `third_party/BehaviorTree.CPP`,构建零网络;
  `-DNEBULABT_BT_CPP_VENDOR=OFF` 或 `-DNEBULABT_BT_CPP_SOURCE_DIR=<路径>` 可改用系统安装/指定源码)
- (可选)yaml-cpp 0.7+,启用 `NEBULABT_WITH_YAML` 时需要

### BT.CPP 4.9 → 4.11 行为收紧(存量树迁移检查单)

NebulaBT v1.7.0 起随库发布 BT.CPP 4.11。若你的树在 4.9 下能加载,以下收紧项
可能让它在 4.11 下**加载期报错或行为变化**——多为"以前静默容错,现在显式报错":

1. **Script 字面量是字符串**:`"1" + "2"` 得 `"12"`(拼接),`"10" < "2"` 按文本比较。
   做算术/数值比较必须用显式数字(`x = 1; y = 2; x + y`)。复合赋值/一元负号/位运算
   作用在字符串字面量上会直接抛错
2. **数值转换严格化**:JSON 里的分数/NaN/越界值出现在整数端口(如 int 数组元素、
   `async_delay`)会抛异常,不再静默截断;double→float 溢出同样抛错
3. **黑板写入类型规则收紧**:经 SubTree 重映射的写入遵循与本地写入相同的类型规则,
   不可转换的字符串写入强类型父键现在抛异常(不再存成 string)
4. **SubTree 字面量默认值的创建期规则**:模型端口带字面量默认值且未显式重映射时,
   创建树时就把默认值写进 SubTree 黑板——**父黑板里运行时才出现的同名键会被默认值
   遮蔽**(如 Script 在运行期才写的键)
5. **保留名扩大**:`Finally` 成为内置节点 ID;`_onlyIf`/`_onStart` 成为保留属性——
   自注册同名节点/同属性会报错
6. **显式节点语法按模型名校验**:`<Action ID="My.Action"/>` 这类带非法字符或保留名
   (`Root`)的显式 ID,以前能加载,现在抛错
7. **Reactive 组合校验**:ReactiveSequence 下两个及以上直接子节点为 AsyncSequence/
   AsyncFallback(其中至少一个 AsyncFallback)时加载失败

自查方法:`nebula validate <tree.xml>`(加载期校验即 BT.CPP 解析,以上问题当场暴露)
+ `nebula doc <tree.xml>`(能出流程图 = 能加载)。

### 集成到你的项目

方式一，使用 FetchContent。将 `<commit-sha>` 替换成已验证的完整提交哈希。

```cmake
include(FetchContent)
FetchContent_Declare(nebulabt
  GIT_REPOSITORY https://github.com/Super-DDG/NebulaBT.git
  GIT_TAG <commit-sha>)
FetchContent_MakeAvailable(nebulabt)

target_link_libraries(your_app PRIVATE nebulabt::nebulabt)
```

方式二:安装后 `find_package`

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
cmake --install build --prefix /opt/nebulabt
```

```cmake
find_package(nebulabt CONFIG REQUIRED)   # -DCMAKE_PREFIX_PATH=/opt/nebulabt
target_link_libraries(your_app PRIVATE nebulabt::nebulabt)
```

### 构建本项目自身

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
cd build && ctest --output-on-failure
```

可选开关:`NEBULABT_BUILD_EXAMPLES` / `NEBULABT_BUILD_TESTS` /
`NEBULABT_BUILD_TOOLS` / `NEBULABT_BUILD_BENCH`(默认 ON);
`NEBULABT_BT_CPP_SOURCE_DIR` 指向本地 BehaviorTree.CPP 源码(离线构建);
`NEBULABT_SANITIZE=address|undefined|thread` 出消毒器构建(测试加固,
性能基线见 [benchmarks.md](../../benchmarks.md))。

---

## 3. 快速上手

最小可运行示例(完整代码见 [examples/hello_tree](../../../examples/hello_tree/main.cpp)):

```cpp
#include <iostream>
#include <nebulabt/core/engine.hpp>
#include <nebulabt/sdk/action.hpp>
using namespace nebulabt;

// ① 一个同步业务节点
class Greet : public NebulaAction {
public:
  BT::PortsList providedPorts() const override {
    return { BT::InputPort<std::string>("who") };
  }
  BT::NodeStatus start(NebulaCtx& ctx, const Done&) override {
    std::cout << "hello, " << ctx.in<std::string>("who") << "\n";
    return BT::NodeStatus::SUCCESS;
  }
};

int main() {
  Engine engine;                                       // ② 引擎
  engine.registerAction("Greet", std::make_shared<Greet>());  // ③ 注册

  // ④ 定义行为树
  const char* xml = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="hello">
      <Greet who="{user}"/>
    </BehaviorTree>
  </root>)";

  TaskSpec spec;
  spec.params["user"] = "nebula";                        // ⑤ params 注入黑板
  auto task = engine.submitFromText(xml, spec);         // ⑥ 提交
  if (!task) { std::cerr << task.error() << "\n"; return 1; }
  return task.wait() == TaskState::Succeeded ? 0 : 2;   // ⑦ 检查终态
}
```

七个步骤就是全部骨架:**定义节点 → 注册 → 写树 → 提交 → 等结果**。
