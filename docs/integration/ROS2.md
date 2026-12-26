# M09.2 · ROS 2 服务与话题发布

[示例程序](../../examples/ros2/main.cpp) 在同一进程内创建 ROS 2 Jazzy 服务、客户端、发布器和订阅器。巡检服务返回字符串，行为树把它放入黑板，再发布到报告话题。订阅端收到正确文本且任务成功时程序返回 0。无需机器人或 Studio。

```xml
<Sequence>
  <Robot_Inspect report="{result}"/>
  <Robot_Report text="{result}"/>
</Sequence>
```

## 构建和运行

从仓库根目录开始。先在普通 C++17 环境安装 SDK，再加载 ROS 2 Jazzy（需要 rclcpp、std_msgs、std_srvs）。示例是独立 CMake 工程，默认构建不发现或链接 ROS。

```bash
cmake -S . -B build/sdk -DNEBULABT_BUILD_EXAMPLES=OFF -DNEBULABT_BUILD_TESTS=OFF
cmake --build build/sdk -j 3
cmake --install build/sdk --prefix "$PWD/build/install"
source /opt/ros/jazzy/setup.bash
cmake -S examples/ros2 -B build/ros2 -DCMAKE_PREFIX_PATH="$PWD/build/install"
cmake --build build/ros2
./build/ros2/ros2_loopback
```

期望输出包含 `inspection complete`。示例使用节点私有名称 `~/inspect` 和 `~/report`，最多等待 10 秒完成发现。测试时请使用独立 ROS 域，避免与其他同名节点通信。

## 接入宿主

包含 `<nebulabt/adapters/ros2.hpp>`，在 [AdapterPlugin](ADAPTERS.md) 的 bind 回调里注册操作。宿主保留 ROS 节点、执行器和 QoS 配置，负责持续处理回调。不要在同一个单线程 ROS 回调中阻塞等待树完成。不同设备可以分别注入客户端和发布器。

- `ros2::service(builder, name, pool, client, encode, decode, ports, timeout)` 中的 encode 接收 WorkContext 并返回请求的 shared_ptr。decode 把服务响应映射为 WorkResult，业务失败也应显式映射。服务未就绪立即返回 ROS_UNAVAILABLE，空请求或响应分别返回 ROS_INVALID_REQUEST 和 ROS_EMPTY_RESPONSE。
- `ros2::publish(builder, name, pool, publisher, encode, ports, timeout)` 中的 encode 返回消息对象。成功仅表示 publish 调用返回。需要确认设备动作时应另行设计回执。
- 两个接口都默认空端口、5 秒超时，要求正超时。端口字面量在 inputs 中可能是字符串，请在转换时校验类型。回调可能并发执行，避免捕获悬空引用。

## 调度和取消

每次服务等待占用一个有界工作线程。等待期间约每 5 毫秒检查取消标记。根据并发预算配置线程池，避免让大量慢服务挤占发布线程。队列满返回 EXECUTOR_FULL，截止时间包含排队，超时返回 WORK_DEADLINE。异常由执行器转成 WORK_EXCEPTION。

取消或超时后，工作线程按请求 ID 清理客户端仍在等待的请求。迟到结果不会重新完成任务。取消只能停止本地等待，不能撤回已发送的请求或消息，也不能强制打断阻塞的用户回调。不要自动重试非幂等设备操作。退出前先停止提交、结束任务并等待工作线程退出，再关闭 ROS 上下文。

默认的 nebulabt_ros2 测试使用模拟客户端验证并发取消、晚到响应、超时和端口传递。独立的 ros2-jazzy CI 任务使用 ROS 中间件运行回环。此版本未封装 ROS Action 目标、反馈、远端取消或持续订阅节点。
