# 在离线仿真里验证分支

[手册目录](../README.md) · [English](../../en/studio/debug.md)

重新打开 studio.html 的默认示例，进入“行为树编辑”→“离线调试”。使用原始示例，仿真器不支持上一节新增的 Timeout。

1. 选 SendCommand。模拟结果设 SUCCESS，虚拟耗时 125，执行后写入 `{"sent":true}`。点击“保存模拟并重置”。
2. 在 WaitForAck 上设置断点，键为 sent，值为 JSON 布尔量 true。点击“继续”。
3. 核对下图。左侧 sent 为 true，底部虚拟时间 125 ms，执行停在 WaitForAck 之前。点击“上一步”回到写入前，再单步推进。
4. 把 SendCommand 改为 FAILURE，保存后再继续。Sequence 应提前结束，WaitForAck 保持 IDLE。

![模拟发送完成后在 WaitForAck 命中断点](../../images/studio/simulation.png)

F5 继续，F10 单步，Esc 暂停。普通业务叶节点默认模拟成功。仿真不调用 C++ 或设备，不支持并行、超时、重试和子树调用。这些行为请在真实宿主验证。实时观察断点只冻结视图。

---

← [从画布导出可复用工程](editor.md) · [从等待链定位到失败帧](replay.md) →
