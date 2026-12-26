# M09.4 · 在游戏主线程驱动行为树

一个世界可以共享一个 GameLoop。宿主每帧调用一次 tick，多个 NPC 共用调度预算。构造、调用和析构都在同一个游戏线程进行。默认安装 Game_Wait，无需启动额外的游戏循环。

```cpp
#include <nebulabt/adapters/game.hpp>
using namespace std::chrono_literals;

nebulabt::game::GameLoop world;
auto npc = world.engine().submitFromText(R"(
<root BTCPP_format="4"><BehaviorTree ID="Guard">
  <Repeat num_cycles="8">
    <Sequence><Game_Wait ms="64"/><AlwaysSuccess/></Sequence>
  </Repeat>
</BehaviorTree></root>)");

// 启动首批任务，随后在宿主帧回调里传入实际帧间隔。
world.tick(0us);
auto stats = world.tick(16667us, {128, 2ms});
```

用实际注册的决策动作替换 AlwaysSuccess。不要在主线程等待 task.wait()。在 Unreal 等引擎的世界级 Tick 回调里，可把 DeltaSeconds 转为微秒后传给同一实例。若宿主已缩放 DeltaSeconds，保持默认倍率。这里只提供标准 C++17 接口，没有引擎专用二进制插件。

## 选择唤醒频率

近、中、远三组可分别使用 16、64、256 毫秒。用 `<Game_Wait ms="{interval}"/>` 从黑板读取正整数，每次进入等待节点时重新读取。已开始的等待不会因黑板变化重排。定时器只在到期后参与调度，积压会推迟执行，不会补跑错过的周期。优先使用 Game_Wait，原生 BT.CPP 的 Sleep 等节点可能使用真实时间。不要在同步循环中无限执行成功节点。

- `world.setScale(500)` 为半速，1000 为原速，2000 为双速。有效范围 1 至 16000。输入时间以微秒计，单帧最多一小时，未满一毫秒的部分跨帧保留。
- `world.setPaused(true)` 冻结时间与回调分发。恢复时只传当帧间隔。暂停不会冻结外部 I/O，完成与取消回调可能积压。暂停时返回零作业且不采样队列。需要处理队列但不推进时间时，在非暂停状态调用 tick(0us)。
- 已有 Engine 可使用 VirtualClock、setExternalLoop() 与 installAdapter(nebulabt::game::cadence())，然后调用 advanceFrame(delta_ms, budget)。帧接口先推进时间再派发，首次提交后可用零增量启动任务。勿混用会排空队列的 poll 或 advanceTime。错误模式、跨线程或递归推进会抛出逻辑异常。

## 读懂预算

默认每帧最多 128 个调度作业，墙钟软预算 2 毫秒。一个定时器回调和它唤醒的作业可能各占一个名额，一个作业可能执行多个树节点。到期定时器与普通作业同时积压时跨帧轮流执行。设为 `{128, 0us}` 可只限制数量，便于可重复测试。

调度器在作业之间检查耗时，以本帧已观察到的最长作业耗时预留空间。正在执行的代码不能被抢占，长回调或系统抢占仍可能超时。把阻塞调用交给[有界执行器](../architecture/EXECUTORS.md)。FrameStats 提供 game_ms、jobs、elapsed 和 ready_remaining。最后一项表示返回时仍有就绪工作，不包括未来的定时器。若持续积压，可降低远处 NPC 的唤醒频率，或将树的创建分散到多帧。

## 复现千个 NPC 的负载

```bash
cmake --preset release
cmake --build --preset release --target nebulabt_game_bench -j 3
./build/release/benchmarks/nebulabt_game_bench
```

[基准](../../benchmarks/bench_game.cpp) 在计时前提交 1,000 棵树，每棵执行 8 次计数动作，每帧推进 16 毫秒游戏时间。检查全部任务成功、总计 8,000 次决策且单帧不超过 128 个作业。输出累计帧数、积压帧数、超预算帧数和调度耗时分位数。结果不含 XML 加载、寻路、物理、渲染和帧间等待，不能据此推算整款游戏的 FPS。
