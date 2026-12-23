# 历史手册 · 节点、线程、错误码与实践

[返回索引](../../USAGE.md) · [当前开发手册](../../zh-CN/README.md)

> 此页保留早期版本示例和迁移记录。当前用法请优先查阅开发手册。

## 12. 内置节点参考

### NebulaBT 提供

| 节点 | 端口 | 语义 |
|---|---|---|
| `ForEach` | array, element(out), element_json(out), continue_on_failure | 集合遍历;vector<string>、json 数组或 ';' 字符串;json 数组的对象元素经 `element_json`(真实 json)供下游结构化消费 |
| `WhileLoop` | max_iterations(默认 1000) | condition+body 真 while;body SUCCESS 后重估条件;condition FAILURE = 正常退出(SUCCESS) |
| `SwitchN` | variable, case_1..case_32 | 分发;default 恒为最后一个子节点 |
| `RetryWithDelay` | attempts, delay_ms, budget_ms | 重试;次数与墙钟任一用尽即失败 |
| `Checkpoint` | id | 子节点成功后拍全量黑板快照;恢复时跳过并还原 |
| `Compensable` | id | **双子:[主工作, 补偿]**。主工作 SUCCESS 即武装;任务 FAILED 时引擎**逆序自动执行**已武装补偿(超时路径同,取消不触发);补偿失败记 `COMPENSATION_FAILED` 并继续逆序 |
| `ReactiveGuard` | while_true, period_ms(默认 100) | 运行期守护:进入前与子树 RUNNING 期间持续检查黑板 bool 键;false/缺失(fail-closed)→ halt 子树 + `GUARD_VIOLATED` + FAILURE。安全区/e-stop 刚需 |
| `LLMDecision` | prompt, branches, branch(out), reason(out) | LLM 只做"选分支":客户端经能力接口注入(核心零 HTTP 依赖);输出不在 branches 集合内 → `LLM_INVALID_BRANCH`(幻觉拦在节点边界)。见 §16 |

`Compensable` 用法(Saga:扣了 A、B 失败,忘补偿 A 在结构上不可能发生):

```xml
<Sequence>
  <Compensable id="reserve">
    <ReserveStock/>          <!-- 主工作(有副作用) -->
    <ReleaseStock/>          <!-- 补偿:正常运行永不执行;声明即生效 -->
  </Compensable>
  <Ship/>                    <!-- 这里失败 → 引擎自动逆序补偿 -->
</Sequence>
```

### BT.CPP 4.11 内置(常用子集)

| 类别 | 节点 |
|---|---|
| 控制 | Sequence, Fallback, Parallel, ReactiveSequence, ReactiveFallback, IfThenElse, WhileDoElse, Switch2~6, SubTree |
| 装饰 | Inverter, Timeout(msec), Delay(delay_msec), RetryUntilSuccessful(num_attempts), Repeat, RunOnce, ForceSuccess, ForceFailure, Precondition |
| 动作/条件 | Script(code), ScriptCondition(code), SetBlackboard, Sleep(msec), AlwaysSuccess, AlwaysFailure, WasEntryUpdated |

---

## 13. 线程模型

- **调度线程**负责树的 tick、节点 `start`/`halt` 和 journal 回调。
- 树包含 BT.CPP 的 `Sleep`、`Delay` 或 `Timeout` 时，调度器每 5 ms 检查其原生唤醒信号，只在收到信号时推进树。这些原生节点的计时由 BT.CPP 提供。
- **`done` 回调**:可在**任意线程**调用;框架自动投递唤醒,结果类型化写回端口;
  跨线程失败走 `__fail_code` 保留键,不要在回调线程里触碰 ctx
- **不需要锁**:节点内部状态只在调度线程被触碰(除非你在自己的异步线程里读写共享业务对象——那是你的锁)
- **线程安全承诺**:TaskHandle 的 state/failures/journal/explain、
  Engine 的注册与提交(内部已串行化树创建;多引擎实例之间天然并行)
- **explain()**:RUNNING 期间安全(M7 调度线程快照);唯调度线程自调用
  会降级为无树快照
- **Engine 析构**:自动取消全部活动任务并排空调度器,`wait()` 不会挂死

---

## 14. 错误码约定

| 错误码 | 来源 | 含义 |
|---|---|---|
| `NODE_FAILURE` | 框架 | 动作返回 FAILURE 但未调 `ctx.fail()`(兜底) |
| `ACTION_EXCEPTION` | 框架 | `start` 内抛出未捕获异常 |
| `TICK_EXCEPTION` | 框架 | 树 tick 抛出异常(如 Compensable 子树数不符) |
| `TASK_TIMEOUT` | 框架 | 任务级超时触发 |
| `TASK_WATCHDOG` | 框架 | watchdog 静默超限且 halt_on_trigger 开启 |
| `GUARD_VIOLATED` | 框架 | ReactiveGuard 条件破坏(fail-closed) |
| `COMPENSATION_FAILED` | 框架 | 补偿子树未成功;不影响其余补偿继续 |
| `LLM_INVALID_BRANCH` | 框架 | LLM 输出不在允许分支集(幻觉拦截) |
| `LLM_TIMEOUT` | 框架 | LLM 客户端超过 `timeout_ms` 未响应(节点级超时) |
| `LLM_NO_BRANCHES` | 框架 | LLMDecision 的 branches 端口为空 |
| `PORT_OUTPUT_ERROR` | SDK | `ctx.out` 写端口失败(端口未声明等) |
| 你的业务码 | 你 | 全大写下划线;**建议进登记表**(见 8.2.1) |

终态 reason 参照:`tree returned FAILURE` / `task timeout` /
`task watchdog` / `canceled by request`。

---

## 15. 最佳实践与反模式

**做:**

1. **树里只有业务编排**——重试/超时/降级交给装饰器与策略,不写业务 if-else
2. **失败必须可解释**——`ctx.fail` 带上业务上下文("no water bottle at shelf_b" 优于 "failed")
3. **每个 Checkpoint 对应一个真实业务安全点**——副作用已落库/已物理完成的位置
4. **pack + schema 常态化**——提交校验 + CI validate 是你的回归防线
5. **异步动作必实现 halt**——取消路径的资源清理由此驱动
6. **循环体记得 max_iterations 兜底**(WhileLoop 有默认 1000,够用但要知道)

**不做:**

1. **不在 `start` 里阻塞**(sleep/同步 RPC)——返回 RUNNING + done,让引擎保持响应
2. **不轮询**——需要等待就 `done` 或 `RetryWithDelay`;黑轮询会让事件驱动失效
3. **不把一棵树写成 300 行**——层级化:子树 + 端口参数化,单屏能读完一棵树
4. **不用黑板当全局变量转储**——键要进 schema,数据流要能从树上读出来
5. **不让非幂等节点裸露在 Checkpoint 之外**再谈恢复
6. **不手写补偿分支**——用 `Compensable` 声明,让引擎逆序执行
7. **不在回调线程里触碰 ctx**——跨线程失败走 `__fail_code` 保留键
8. **不用 `KeepRunningUntilFailure`/`Repeat` 包裹纯同步子树做无限循环**——
   "子树同步完成 + resetChild + return RUNNING"的循环需要"下一次 tick"推进,
   事件驱动模型里那次 tick 原本只能由异步事件触发。引擎现在有兜底:树 RUNNING
   而无任何待决事件(无在途异步完成、无节点定时器)时按
   `EngineLimits::fallback_tick_ms`(默认 50ms)兜底 tick 并告警一次,树不会
   停摆——但循环节奏被兜底周期粗化、且每次推进都是全树重 tick。正解仍是以
   **异步动作结尾**(事件驱动)或 **task-per-cycle**(`onFinished` 里提交下一轮,
   `spec.params` 手动携带跨轮数据)

### 15.1 同键黑板端口类型必须完全一致(含符号性)

黑板键被首次写入时锁定类型(BT.CPP 行为):同键先被 `OutputPort<int>` 写入、
再被 `OutputPort<unsigned>` 读取会报
`port was initially created with type [int] and later [unsigned int]`。
叠加 params 注入规则(schema 声明 int 注入真实 int)后更容易意外触发。
同键的所有读写端口声明**完全一致的类型**;将被内置节点以 `unsigned`
读取(如某些 BT.CPP 节点的计数端口)的键,注入与写出端同样用 `unsigned`。
