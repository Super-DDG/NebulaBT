# M09.5 · 嵌入式 Linux 板级适配

[模拟板](../../examples/embedded_board.cpp) 演示开关输入驱动指示灯，以及从串口读取两个字节后发送一帧经典 CAN 数据。无需设备、root 权限或外部服务。

```bash
cmake --preset dev
cmake --build --preset dev --target embedded_board nebulabt_board_io -j 3
./build/dev/embedded_board
ctest --preset dev -R '^(embedded_board|nebulabt_board_io)$'
```

示例输出包含 `CAN id=291 bytes=2 LED=1`。291 为十六进制 0x123。

## 接入自己的驱动

包含 `<nebulabt/adapters/embedded.hpp>`，链接 `nebulabt::nebulabt`。在宿主初始化时打开设备、绑定引脚和串口、配置波特率及 CAN 过滤器。填入 Board 回调后调用 `engine.installAdapter(nebulabt::embedded::board(io), "Panel")`。不同板卡可使用不同实例名。只有提供了回调的节点才会注册，空板会被拒绝。

```xml
<Sequence>
  <Panel_GpioRead level="{switch_on}"/>
  <Panel_GpioWrite level="{switch_on}"/>
  <Panel_UartRead hex="{data}"/>
  <Panel_CanWrite hex="{data}"/>
</Sequence>
```

| 回调 | 节点后缀 | 端口和限制 |
| --- | --- | --- |
| gpio_read / gpio_write | GpioRead / GpioWrite | level 布尔量，写入也接受字面量 true、false、1、0 |
| uart_read / uart_write | UartRead / UartWrite | hex 字符串，单次最多 256 字节 |
| can_read / can_write | CanRead / CanWrite | hex 字符串，单帧最多 8 字节，宿主固定标准或扩展 ID |

每字节使用两个十六进制字符，保留前导零。读取输出大写，写入接受大小写，不接受空串、分隔符或 0x 前缀。驱动负责 UART 分包和缓存，读取成功时填写 bytes 与 size。CAN 标准 ID 范围为 0 至 0x7FF，扩展 ID 为 0 至 0x1FFFFFFF。回调收到配置的 CanId，实际接收过滤由驱动完成。当前不含 CAN FD、远程帧和零长度帧发送。

回调在调度线程同步调用，每次只尝试一次。返回 Result::Ok 表示本次操作完成，Busy 表示未发生传输，Error 表示失败。对应失败码为 IO_BUSY 和 IO_ERROR。部分写入不能假定为 Busy，应由驱动记录进度或报告错误。框架不自动重试。输入错误使用 IO_LEVEL、IO_HEX、IO_LENGTH，非法写入不会调用驱动。请确保捕获的对象比引擎活得更久，不要保留临时包引用。阻塞式驱动请改用[有界执行器](../architecture/EXECUTORS.md)。

## 主循环与资源预算

示例用 VirtualClock 和 setExternalLoop() 在宿主线程驱动作业。每轮将实际流逝的毫秒数传给 advanceFrame，保留不足一毫秒的余数。示例的 1 毫秒步长仅用于模拟。每轮最多四个调度作业，一个作业可以执行多个节点。ready_remaining 为假仅表示当前无就绪作业，真实宿主仍需继续驱动未来定时器。不要在回调里阻塞或嵌套轮询。

可选的 embedded::limits() 限制 16 个活动任务、32 个普通待执行作业、64 个定时器、每任务 64 条内存日志、32 个信号键、64 个事件和 32 个状态键，并关闭跨任务黑板保留。在提交前按设备需要调整并调用 setLimits。日志截断可能影响恢复。固定包缓冲区与计数限制不保证堆内存上限，XML、黑板和任务仍会动态分配。引擎初始化仍需系统线程支持。本版面向带 C++17 运行库的 Linux 主机，未验证裸机、RTOS 或硬实时环境。

## 从 x86 Linux 交叉编译

在 Debian 或 Ubuntu 安装 g++-aarch64-linux-gnu 和 qemu-user 后运行：

```bash
cmake -S . -B cross -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-linux-gnu.cmake \
  -DCMAKE_BUILD_TYPE=MinSizeRel -DNEBULABT_WITH_STUDIO=OFF \
  -DNEBULABT_BUILD_TOOLS=OFF -DNEBULABT_BUILD_BENCH=OFF
cmake --build cross --target embedded_board nebulabt_board_io -j 3
aarch64-linux-gnu-size cross/embedded_board
qemu-aarch64 -L /usr/aarch64-linux-gnu cross/embedded_board
qemu-aarch64 -L /usr/aarch64-linux-gnu cross/tests/nebulabt_board_io
```

QEMU 执行交叉编译出的用户态程序。GPIO 电平、串口时序和 CAN 总线行为仍需在实板验证。size 统计可执行文件分段，不能代替运行时峰值内存测量。
