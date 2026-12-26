# M09.3 · HTTP 与 MQTT

[订单示例](../../examples/cloud/main.cpp) 读取订单，提交给服务，再把成功回执发布到 MQTT。宿主绑定地址和主题，行为树用黑板传递文本。默认构建与 ROS 2 适配器都无需 libcurl。

```xml
<Sequence>
  <Cloud_Fetch body="{order}"/>
  <Cloud_Submit payload="{order}" key="order-42" body="{receipt}"/>
  <Cloud_Notify payload="{receipt}"/>
</Sequence>
```

## 本机回环

需要 CMake、C++17、带 MQTT 的 libcurl 开发包（至少 7.71）及 Python 3.12。Ubuntu 24.04 可安装 libcurl4-openssl-dev 和 python3-venv。Python 仅供测试使用。从仓库根目录执行：

```bash
python3 -m venv build/cloud-venv
. build/cloud-venv/bin/activate
python -m pip install amqtt==0.12.2
cmake -S . -B build/sdk -DNEBULABT_BUILD_EXAMPLES=OFF -DNEBULABT_BUILD_TESTS=OFF
cmake --build build/sdk -j 3
cmake --install build/sdk --prefix "$PWD/build/install"
cmake -S examples/cloud -B build/cloud -DCMAKE_PREFIX_PATH="$PWD/build/install"
cmake --build build/cloud
ctest --test-dir build/cloud -V
```

由 CTest 启动临时 HTTP 服务、MQTT broker 和独立订阅客户端，均使用本机回环地址。测试程序从驱动接收取消信号，请通过 CTest 运行。日志中故意失败的任务覆盖拒绝无效键、连续 503、400、大响应及超时。最终应看到 HTTP retry, MQTT receipt, error limits and cancellation passed。

## 接入宿主

链接 nebulabt::nebulabt 和 CURL::libcurl，包含 `<nebulabt/adapters/cloud.hpp>` 和 `<nebulabt/core/engine.hpp>`。宿主在创建工作线程前调用并检查 curl_global_init，待所有引擎、任务与线程池销毁后再调用 curl_global_cleanup。

```cpp
auto pool = std::make_shared<nebulabt::ThreadPoolExecutor>(4, 32);
nebulabt::Engine engine;
engine.installAdapter({"Cloud", "1", [pool](nebulabt::AdapterBuilder& b) {
    namespace cloud = nebulabt::cloud;
    cloud::http(b, "Fetch", pool, "https://orders.example.com/next");
    cloud::http(b, "Submit", pool, "https://orders.example.com/submit",
                {cloud::Method::Post, 3});
    cloud::mqttPublish(b, "Notify", pool, "mqtt://127.0.0.1:1883/orders/ready");
}});
```

| 节点 | 输入 | 成功结果 |
| --- | --- | --- |
| HTTP GET | 无 | body 文本，status 整数 |
| HTTP POST | payload 字符串，key 幂等键 | 同 GET |
| MQTT 发布 | payload 字符串 | 本地发送完成，不保证订阅端已处理 |

HTTP 仅将 2xx 视为成功，不跟随重定向。POST 按原始字节发送 payload，使用 libcurl 默认表单类型，调用者负责表单编码。默认响应上限 1 MiB，超限返回 HTTP_RESPONSE_LIMIT。状态错误为 HTTP_STATUS，网络错误为 HTTP_TRANSPORT。地址来自可信宿主配置，禁止在 XML、URL 或幂等键中放置凭据。

## 重试与交付边界

- HttpOptions 依次配置方法、总尝试次数（1 到 5，默认 1）、超时（默认 5 秒，最长 1 小时）和响应字节上限。只有 502、503、504 以及部分连接、解析、收发故障会重试。等待依次为 50、100、200、400 毫秒。调度器的总截止时间覆盖排队、重试和等待。
- POST 启用重试时必须传入 key，所有尝试复用同一 Idempotency-Key。允许 1 至 128 个 ASCII 字母、数字及点、下划线、冒号、短横线。缺失或非法时返回 HTTP_KEY，不发请求。为每笔逻辑操作使用独立且可恢复的键，服务端必须实现去重。示例固定值只对应一笔订单。
- 工作线程在网络调用和退避期间保持占用。取消由进度回调协作处理，无法撤回已提交的业务操作。超时返回 WORK_DEADLINE。上层树的重试会再次执行整个节点，请避免叠加重试。
- MQTT 使用明文 mqtt:// 和固定主题，QoS 0，单次发送，失败为 MQTT_PUBLISH。只适合受控网络中的非敏感消息。当前不含 MQTT TLS、持久会话、订阅节点或事务性发件箱。若提交已成功但发布失败，应单独补发通知，避免重新创建订单。
