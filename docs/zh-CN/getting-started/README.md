# 01–03 · 跑通第一棵树

[手册目录](../README.md) · [English](../../en/getting-started/README.md)

**01 先看执行单位。** 一棵行为树定义步骤，一次提交创建一个任务。每次巡检都有自己的工件编号和执行状态。同一台相机可以被多个任务申请，能否同时使用取决于资源声明。应用进程负责设备连接，Studio 可以稍后接入。

**02 从源码构建。** Linux 上准备 Git、Make、C++17 编译器、CMake 3.16+。默认 Full 构建包含后面使用的工具。仓库已含 BehaviorTree.CPP。已有源码时从第三行执行，后续命令均从仓库根目录开始。

如果当前分支还没有 `examples/learning`，请在构建前运行 `git switch feature/m11-p0-docs`。

```bash
git clone https://github.com/Super-DDG/NebulaBT.git
cd NebulaBT
cmake --preset release
cmake --build --preset release --target hello_tree -j 4
./build/release/examples/hello_tree/hello_tree
```

**03 读输出。** 依次检查 `hello, nebula!`、`hello, world!` 和 JSON 执行报告。打开 [main.cpp](../../../examples/hello_tree/main.cpp)，把 `user` 参数改成自己的名字，重新构建 hello_tree。第一行来自黑板，第二行是 XML 字面量，因此只有第一行变化。


需要安装到系统时，可以把暂存目录换成 `/usr/local`：

```bash
sudo cmake --install build/release --prefix /usr/local
```

没有管理员权限时使用 `$HOME/.local`，并在下游项目中设置 `CMAKE_PREFIX_PATH`。版本升级规则见[发布与升级策略](../../RELEASE.md)。

## 把 SDK 装到本地

下面的项目只链接安装后的 SDK，能验证你的应用离开框架源码是否仍能构建。安装前构建所有默认目标。首次配置时 CMake 会把 XML 复制到运行目录。

```bash
cmake --build --preset release -j 4
cmake --install build/release --prefix "$PWD/build/sdk"
cmake -S examples/learning -B build/learning -DCMAKE_PREFIX_PATH="$PWD/build/sdk"
cmake --build build/learning -j 3
ctest --test-dir build/learning --output-on-failure
```

看到 `100% tests passed` 后进入下一节。需要在已有项目中接入时，复制 [CMake 配置](../../../examples/learning/CMakeLists.txt) 中的 `find_package` 和目标链接行，换成自己的目标名。[最小外部工程](../../tutorials/zh-CN/README.md#install)提供完整写法。

---

[04–09 · 给工件生成检验单](../tutorials/actions.md) →
