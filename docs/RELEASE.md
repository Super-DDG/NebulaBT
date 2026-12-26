# 发布流程

NebulaBT 当前以源码和 CMake 安装包为主要分发方式。用户可以下载指定版本源码，编译后安装到系统或自定义前缀。

## 发布前检查

```bash
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release -j 4
ctest --test-dir build/release --output-on-failure
cmake --install build/release --prefix /tmp/nebulabt-stage
```

确认文档示例、安装后的 SDK 和 Studio 测试通过，再更新 `CHANGELOG.md` 和版本号。

## 创建版本

版本号必须同步更新：

- `project(nebulabt VERSION ...)` in `CMakeLists.txt`
- `NEBULABT_VERSION_*` in `include/nebulabt/version.hpp`
- `CHANGELOG.md`

提交版本后创建带 `v` 前缀的 Git tag，例如 `v1.19.0`，再推送 tag。CI 会对 tag 执行构建和测试。当前仓库不自动上传二进制包，发布内容是源码、CMake 安装结果和 GitHub Release 说明。

## 用户安装

```bash
git clone --branch v1.19.0 https://github.com/Super-DDG/NebulaBT.git
cd NebulaBT
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release -j 4
sudo cmake --install build/release --prefix /usr/local
```

没有系统安装权限时，把 `/usr/local` 换成用户目录，例如 `$HOME/.local`，并将该目录加入下游项目的 `CMAKE_PREFIX_PATH`。

仓库的 `release` workflow 会在 `v*` tag 上重新构建、运行测试并上传源码压缩包及 SHA-256 校验文件。二进制仍由使用方在目标系统上编译安装，以便匹配本机编译器、标准库和依赖版本。
