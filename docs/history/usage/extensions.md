# 历史手册 · Agent、通用宿主与常见问题

[返回索引](../../USAGE.md) · [当前开发手册](../../zh-CN/README.md)

> 此页保留早期版本示例和迁移记录。当前用法请优先查阅开发手册。

## 16. Agent 骨架:LLM 提议,守护裁决(M8)

LLM 决策纳入结构化控制流——**LLM 只做"选分支",控制流仍在树里**:

```cpp
#include <nebulabt/nodes/llm_decision.hpp>

// 能力接口注入你的 LLM 客户端(核心库零 HTTP 依赖)
LlmDecision::Client client = [](const nlohmann::json& req, Done done) {
  myLlm.complete(req.dump(), [done](std::string text) {   // 任意线程
    done(BT::NodeStatus::SUCCESS, nlohmann::json::parse(text));
  });
};
engine.registerAction("LLMDecision", std::make_shared<LlmDecision>(client));
```

```xml
<Sequence>
  <SenseWorld situation="{situation}" in_combat="{in_combat}"/>
  <LLMDecision prompt="{situation}" branches="patrol,engage,retreat"
               branch="{decision}" reason="{why}"/>
  <SwitchN variable="{decision}" case_1="patrol" case_2="engage" case_3="retreat">
    <WhileLoop>...</WhileLoop>
    <ReactiveSequence>                                  <!-- 守护段 -->
      <SenseWorld in_combat="{in_combat}"/>             <!-- 每 tick 刷新感知 -->
      <ReactiveGuard while_true="{in_combat}" period_ms="30">
        <Engage/>                                       <!-- 条件破坏即 halt -->
      </ReactiveGuard>
    </ReactiveSequence>
    <Retreat/>
  </SwitchN>
</Sequence>
```

这个组合的性质(完整可跑示例见 `examples/game_npc` 场景 E):

- **幻觉拦截**:输出不在 branches 集合 → `LLM_INVALID_BRANCH`,污染不了控制流
- **守护裁决**:决策不可信的前提是守护条件持续成立——玩家撤离时
  ReactiveGuard 否决 LLM 的 engage 决策、halt 在途工作(`GUARD_VIOLATED`)
- **可恢复/可审计**:Checkpoint 让长 agent 任务崩溃后续跑;explain 输出
  决策 + 违规的完整证据链(LLM 决策不可复现,轨迹是唯一审计依据)
- **生成护栏**:`nebula validate --json` 输出机器可读错误——
  LLM 生成树草稿 → 校验 → 错误回灌修复 → 人审入库

---

## 17. 0 编译新增任务:通用宿主(参考 examples/zero_compile)

任务类型 = **通用原语动作的组合 + pack 资产**。宿主只编译一次,新增任务
不改代码、不重编译:

```bash
./build/examples/zero_compile/task_host examples/zero_compile/packs
# REPL:
#   list                        列出已加载的任务类型
#   {"task_type": "PATROL_AREA", "slots": {...}}   提交任务
#   load <dir>                  运行时加载新树包(丢进 packs/ 即生效)
```

宿主内置的通用原语:`Log`(支持 `{key}` 文案插值)/ `Wait` / `SetSlot` /
`CheckSlot`(eq/ne/gt/lt/contains)/ `Fail` + 全部内置节点(Checkpoint/
Compensable/ReactiveGuard/RetryWithDelay/ForEach/WhileLoop/SwitchN)。

配套 SDK 能力:`ctx.inRef(port)` 取端口绑定的键名、`ctx.peek(key)` 按名
读黑板——支撑"按键名检查任意槽位"的条件原语。

要点(来自 [examples/zero_compile](../../../examples/zero_compile)):
- 新任务 = `packs/` 下一个目录(pack.json 或 pack.yaml)+ 一棵树,
  `load` 即时生效,加载期校验照常把关
- 通用原语是你的**能力面**:需要新能力(如 HTTP 调用、话题发布)时
  才写一次 C++,之后所有任务复用
- demo 的 CTest(`zero_compile`)在 CI 常驻:运行中 `load` 新包 →
  新任务类型端到端跑通(含失败路径的重试 + 自动补偿)

---

## 附:常见问题

**Q: 任务卡在 RUNNING 不动?**
`nebula explain <journal>` —— 无 finished 事件即中途崩溃;检查是否有节点既不返回终态也不调 done。

**Q: 恢复后某段还是重跑了?**
确认该段是否在 Checkpoint 之内、检查点 id 是否与上轮一致、resume 时 pack_version 是否被钉住(框架自动,但显式覆盖会失效)。

**Q: 端口值是空的?**
开 L2 校验:键名拼写、是否被某个 Output 写出、params 是否真的传了——加载期全都会告诉你。

---

版本变化见[更新记录](../../../CHANGELOG.md)。
