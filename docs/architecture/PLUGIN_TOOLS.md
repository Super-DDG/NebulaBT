# M09.6 · 从插件工程到 Studio 节点

下面的流程使用安装后的 C++17 SDK、CLI 和独立 Studio。已有安装时直接从第二步开始，替换安装路径即可。

## 1. 安装到本地目录

在 NebulaBT 仓库根目录执行，使用默认构建选项。

```bash
cmake --preset dev
cmake --build --preset dev -j 3
export SDK="$PWD/build/install"
cmake --install build/dev --prefix "$SDK"
export PATH="$SDK/bin:$PATH"
```

## 2. 创建并运行示例插件

在自己的工作目录执行。默认创建与插件同名的新目录，也可在 ID 后指定目标路径。父目录必须存在，已有目标目录会被拒绝。

```bash
nebula plugin init Camera
cmake -S Camera -B Camera/build -DCMAKE_PREFIX_PATH="$SDK"
cmake --build Camera/build
ctest --test-dir Camera/build --output-on-failure
nebula plugin check Camera/plugin.json > catalog.json
```

生成的 plugin.hpp 实现了 Ping 动作和插件工厂，main.cpp 提交示例 XML，CMakeLists.txt 配置构建与测试，plugin.json 定义 Studio 可见的模型，README.md 记录重建命令。宿主包含 plugin.hpp 后调用 `engine.installAdapter(plugin_Camera::make())`。默认标签为 Camera_Ping。

## 3. 在 Studio 使用节点

用浏览器打开安装目录的 bin/studio.html。进入编辑器，打开工程面板，选择“导入插件目录”并加载 catalog.json。关闭面板后，在左侧 Camera 分组点选 Camera_Ping。生成的节点包含以下参数。

```xml
<Camera_Ping count="1" echo="{echo}"/>
```

右侧表单显示端口方向和类型。把 count 改为非整数可查看校验提示。下载工程后重新打开，插件目录与普通业务模型都会恢复。成功导入新目录会整批替换旧插件组，保留普通业务节点。目录内标签与已有普通节点重名时拒绝导入。更换目录前建议保存工作区，移除插件不会自动改写已有 XML。

Studio 只读取 JSON，不加载 C++ 代码，允许与宿主分机运行。运行时仍由宿主链接并安装可信插件。目录使用插件 ID 作为实例名。自定义实例名可通过 [Studio 在线端口发现](../integration/ADAPTERS.md) 获取对应标签。

## 清单与依赖

```json
{
  "format": "nebulabt.plugin/1",
  "id": "Camera",
  "version": "1.0.0",
  "sdk_min": "1.17.5",
  "dependencies": {"Base": "1.0.0"},
  "nodes": {
    "Ping": [
      {"name":"count","direction":"input_port","type":"int","value":"1"},
      {"name":"echo","direction":"output_port","type":"int","value":"{echo}"}
    ]
  }
}
```

示例增加了 Base 依赖。生成 Base 后将两份清单一起传入。以下命令用临时文件避免检查失败时覆盖上次可用目录。

```bash
nebula plugin init Base
nebula plugin check Camera/plugin.json Base/plugin.json > catalog.tmp &&
  mv catalog.tmp catalog.json
```

- 版本用三个十进制整数表示，无前导零或预发布后缀。sdk_min 与当前 CLI 的数字 SDK 版本须同主版本且不高于它。依赖版本精确匹配。检查成功时输出 nebulabt.catalog/1，依赖在使用它的插件之前。宿主应按此顺序调用 installAdapter。
- 单份清单最多 1 MiB。插件 ID、节点局部名、端口名和拼接标签须匹配 `[A-Za-z][A-Za-z0-9_]{0,79}`。端口不能使用 name 或 ID。重复键、缺少依赖、依赖环、版本错误或标签冲突会返回非零状态，诊断写到标准错误。
- 支持 input_port、output_port、inout_port，类型为 int、double、bool 或 string。value 均用字符串。输出及双向端口使用 `{key}`。输入允许黑板引用或字面量，布尔值使用 true 或 false。编辑器按清单检查缺失端口、未声明参数、静态类型和绑定格式，动态黑板值及业务范围由宿主校验。
- 修改动作后请同步更新清单和测试。检查只处理显式提供的清单，不下载依赖，不验证二进制兼容性，也不会核对手写 C++ 与清单是否一致。目录会随工程保存，请勿写入密钥。
