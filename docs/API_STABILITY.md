# API 稳定性与版本策略

NebulaBT 使用语义化版本。公共头文件位于 `include/nebulabt/`，版本号由 CMake 和 `include/nebulabt/version.hpp` 同时发布。

## 稳定等级

| 等级 | 规则 |
| --- | --- |
| Stable | 在同一主版本中保持源代码和行为兼容。破坏性变化进入下一个主版本。 |
| Preview | 接口已经可用，但小版本可能调整。生产接入前应锁定 NebulaBT 版本并运行自己的回归测试。 |
| Internal | 仅供框架内部使用，不保证兼容性。不要从 `src/` 或未文档化的头文件接入。 |

当前 `Engine`、`TaskSpec`、`TaskHandle`、`TaskGroup`、`EnginePool`、`Executor`、资源调度和安装导出目标属于主要接入面。Studio 诊断协议、插件目录格式、`LlmDecision` 和适配器扩展仍按 Preview 处理。

## 升级规则

- 补丁版本修复缺陷，不应改变公共 API。
- 次版本可以增加 API，废弃接口至少保留一个次版本并给出迁移说明。
- 主版本允许删除或改变 API。
- 任何改变对象布局、枚举值、序列化格式或调度语义的提交，都必须更新 `CHANGELOG.md` 并增加迁移说明。
- 生产部署应固定版本或提交，不建议直接跟踪 `main`。

## 兼容性验证

升级前请重新构建宿主程序和插件，并运行安装后的 SDK 测试：

```bash
cmake --build build/release -j 4
cmake --install build/release --prefix /tmp/nebulabt-sdk
python3 tests/test_guide.py /tmp/nebulabt-sdk
```

ABI 兼容性不是当前版本的承诺。跨版本升级应重新编译所有链接 NebulaBT 的 C++ 目标。
