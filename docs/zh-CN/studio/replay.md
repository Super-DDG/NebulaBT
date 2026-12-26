# 从等待链定位到失败帧

[手册目录](../README.md) · [English](../../en/studio/replay.md)

## 无设备回放

```bash
./build/release/tools/nebula studio build/release/demo.html
```

浏览器打开 `build/release/demo.html`。终端最后的 Dispatch FAILED 是预设故障。九帧记录与实时示例使用不同的任务。

![Inspect 的等待链](../../images/studio.png)

选 420 ms 的 Inspect。实线表示流程依赖，橙色虚线指向阻塞者。Inspect 等相机，Pick 等机械臂，Calibrate 等 arm.ready。进入“资源”核对占用者。只重启 Inspect 无法使机械臂就绪。

![Dispatch 超时与执行时间线](../../images/failure.png)

点“跳到失败”，核对 TASK_TIMEOUT，再点“回看这一帧”。在“事件”比较命令和应答的关联 ID。采样窗口里缺少应答不能证明设备没有执行。重试前先核对外部结果。

## 黑板与录制

```bash
./build/release/tools/nebula studio build/release/conveyor.html --sample
```

打开生成的 conveyor.html。使用这个带字段的样例练习搜索 position 并点星标。下图来自同一类 Conveyor 实时采样，实时模式先冻结画面再检查 reading.position_mm。选“只看变化”比较相邻帧，点“回到实时”继续。冻结期间设备和采集仍然运行。

![实时黑板中过滤并固定位置字段](../../images/studio/live.png)

自己的程序要明确允许采集所需字段，参见[录制选项](../../studio/STUDIO_LIVE.md)。导出记录前检查黑板是否包含敏感值。诊断面板分析整个加载窗口，节点累计时间可能重叠，不能直接相加当作 CPU 时间。

---

← [在离线仿真里验证分支](debug.md) · [如何选择并发模型](../guides/choose.md) →
