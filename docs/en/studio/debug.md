# Check a branch in the offline simulator

[Handbook](../README.md) · [简体中文](../../zh-CN/studio/debug.md)

Reopen the default studio.html sample and select **行为树编辑 → 离线调试** (edit → offline debug). Use the original tree because simulation does not support the Timeout added in the editor lesson.

1. Select SendCommand. Set SUCCESS, virtual duration 125 and post-action write `{"sent":true}`. Click **保存模拟并重置** (save and reset).
2. Set a breakpoint on WaitForAck with key sent and JSON boolean true. Click **继续** (continue).
3. Compare the screenshot. The left panel shows sent=true, virtual time is 125 ms and execution stops before WaitForAck. Use **上一步** to rewind before the write, then step forward.
4. Change SendCommand to FAILURE, save and continue. Sequence should stop early with WaitForAck still IDLE.

![Breakpoint before WaitForAck after a simulated send](../../images/studio/simulation.png)

F5 continues, F10 steps, Esc pauses. Ordinary business leaves default to simulated success. Simulation invokes no C++ or devices. Test parallel nodes, timeouts, retries and subtrees on the real host. Live observation breakpoints freeze only the view.

---

← [Export a reusable project from the canvas](editor.md) · [From the wait chain to the failed frame](replay.md) →
