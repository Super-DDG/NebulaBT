# M10.1 · 选择构建档位

在 Linux 上，设备端只执行任务时选 Core。需要从开发机观察设备时选 Lite。开发插件、运行 CLI 或直接从宿主打开 Studio 页面时选 Full。原有构建命令默认使用 Full。

| 默认能力 | Core | Lite | Full |
| --- | --- | --- | --- |
| 行为树、多任务、资源调度、持久化与适配器 SDK | 有 | 有 | 有 |
| StudioRecorder 离线录制 | 无 | 有 | 有 |
| Linux 本机遥测服务 | 无 | 有 | 有 |
| 运行时内嵌 Studio 页面 | 无 | 无 | 有 |
| nebula CLI 和插件生成工具 | 无 | 无 | 有 |

## 构建和安装

使用 CMake 3.16 或更新版本时可使用预设。将下面三行中的 lite 同时替换为 core 或 full 即可切换。每个档位使用自己的构建目录和安装前缀，避免旧版 CLI 或资源文件混入新部署。

```bash
cmake --preset lite
cmake --build --preset lite -j 3
cmake --install build/lite --prefix "$PWD/install/lite"
```

Core 和 Lite 预设使用 Release，关闭示例、测试和基准。Full 预设保留它们。使用已有构建脚本或 CMake 3.16 时也可直接指定档位。

```bash
cmake -S . -B build/target -DNEBULABT_PROFILE=Core -DCMAKE_BUILD_TYPE=MinSizeRel \
  -DNEBULABT_BUILD_EXAMPLES=OFF -DNEBULABT_BUILD_TESTS=OFF -DNEBULABT_BUILD_BENCH=OFF
cmake --build build/target -j 3
```

档位名忽略大小写，未知值会中止配置。直接传入 NEBULABT_PROFILE 只选择运行时与工具能力，示例、测试和基准仍由各自选项控制。Core 和 Lite 始终关闭 CLI。切回 Full 时恢复缓存中的工具开关。YAML 和 Groot2 保持独立可选，默认关闭。

Lite 和 Full 可用 NEBULABT_WITH_STUDIO=OFF 关闭 Linux 服务并保留录制。Full 还可单独用 NEBULABT_EMBED_STUDIO_UI=OFF 移除内嵌页面。Core 或无服务的构建调用 enableStudio 会抛出 std::runtime_error。Lite 由宿主调用 engine.enableStudio() 并把返回的完整会话地址交给[独立 Studio](../studio/README.md)。直接请求该地址的 HTML 返回 404，events 流仍可用。跨机器连接沿用 SSH 隧道。

## 消费已安装的 SDK

```cmake
find_package(nebulabt 1.18 CONFIG REQUIRED COMPONENTS Runtime StudioServer)
message(STATUS "NebulaBT profile = ${nebulabt_PROFILE}")
target_link_libraries(my_app PRIVATE nebulabt::nebulabt)
```

通过 CMAKE_PREFIX_PATH 指向对应安装前缀。可请求的组件为 Runtime、StudioRecorder、StudioServer 和 StudioUI。缺少必需组件时，CMake 会在配置阶段拒绝该安装包。只依赖运行时的程序可以继续使用 find_package(nebulabt CONFIG REQUIRED)。链接导出目标会传递 Core 的 NEBULABT_NO_STUDIO_RECORDER 宏。不要手工混用不同档位的头文件、编译选项和静态库。

## 验证与体积对比

在 Linux 仓库根目录执行 `python3 tests/test_profiles.py`。脚本在临时目录中用同一套 MinSizeRel 编译配置依次构建三档，分开安装，再由独立工程链接。它检查组件、录制、遥测流、页面访问与 CLI，并打印相同模拟板程序去除符号后的文件字节数。需要 Python 3、CMake 和 strip。默认并行度为 3，可通过 CMAKE_BUILD_PARALLEL_LEVEL 调整。

比较对象是同一设备程序的可执行文件。结果受平台、工具链和链接选项影响，不包括动态库、独立 Studio 或运行时内存。三档继续依赖 C++17、线程与 POSIX 环境；Core 不承诺裸机运行或固定内存上限。
