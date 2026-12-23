# 10–13 · 等待传感器，并在中途取消

[手册目录](../README.md) · [English](../../en/tutorials/async.md)

[先构建练习项目](../getting-started/README.md)。打开 [sensor.cpp](../../../examples/learning/sensor.cpp)，观察两次相同的读取为何得到不同结果。

```bash
./build/learning/sensor
```

## 10 回调只能完成本次动作

`Sensor::start` 通过 `ctx.scheduleTimer` 模拟一次 10 ms 读取。注册失败立即返回 FAILURE，成功则复制 `done` 并返回 RUNNING。引擎在动作停止时取消该定时器。换成实际异步客户端时复制输入值，不要把 `ctx` 引用带到回调线程。在 `halt` 中请求终止在途操作，检查设备实际停止结果。框架丢弃迟到的回调并不能停止外部设备。

```cpp
class Sensor final : public NebulaAction {
public:
  BT::PortsList providedPorts() const override { return {}; }
  BT::NodeStatus start(NebulaCtx& ctx, const Done& done) override {
    // Simulate a device without sleeping. The engine cancels this timer on halt.
    if (!ctx.scheduleTimer(10ms, [done] { done(BT::NodeStatus::SUCCESS, {}); }))
      return BT::NodeStatus::FAILURE;
    return BT::NodeStatus::RUNNING;
  }
};
```

```mermaid
sequenceDiagram
    participant Host
    participant Engine
    participant Sensor
    Host->>Engine: submit + poll
    Engine->>Sensor: start
    Sensor-->>Engine: RUNNING
    alt 10 ms
      Host->>Engine: advanceTime
      Engine->>Sensor: timer
      Sensor-->>Engine: done SUCCESS
    else cancel
      Host->>Engine: cancel + poll
      Engine->>Sensor: halt
      Engine-->>Host: Canceled
    end
```

预期输出 `read=Succeeded canceled=Canceled`。第二次取消后再推进 10 ms，状态仍是 Canceled。将第二次的取消移到推进之后，读取就有机会先完成。

## 11 选择通信方式

| 要表达的事实 | 接口 | 容易出错的地方 |
| --- | --- | --- |
| 相机是否已就绪 | publishSignal / WaitForSignal | 值会保留，下一任务也可能看到 |
| 这次工件到达 | WaitForEvent | 用 correlation_id 区分工件，处理历史被淘汰的情况 |
| 库存读数仍有效 | setState / CheckState | 同步检查时效，状态更新不会主动唤醒树 |
| 命令已收到应答 | SendCommand / WaitForAck | 先订阅再提交。收到应答后还要验证业务结果 |

## 12 超时与重试

```bash
./build/release/inspection
./build/release/examples/order_fulfillment/order_fulfillment
```

[巡检](../../../examples/inspection.cpp)的首轮推进 50 ms 后得到 TASK_TIMEOUT，第二轮先发布信号再 poll 得到 SUCCESS。[订单](../../../examples/order_fulfillment/main.cpp)给主支付通道三次机会，间隔 30 ms、预算 2 秒，再回退到备用通道。发货失败触发释放库存。对外部命令重试前先核对结果或使用幂等键。

## 13 停止与等待

`waitFor` 只限制调用方等待时间。`cancel()` 返回 true 说明请求已接受，应继续查看终态。外部循环模式下持续调用 `poll()`，切勿在驱动线程用 `wait()` 等自己。只能调用同步库时参考[阻塞隔离](../guides/choose.md)。

---

← [04–09 · 给工件生成检验单](actions.md) · [14–17 · 三个任务共用一台相机](scheduling.md) →
