# ScriptViceHookVI

[English](README.md) · **简体中文**

ScriptViceHookVI 可以在 Windows x64 上为 **GTA VI 离线剧情模式**加载 `.asi` 模组。运行库不含修改器或内置菜单，模组需单独安装。

## RC4 源码预览

主分支已更新到 **2.0.0-rc.4**。下方下载链接仍指向适用于 Larp 的 RC3。

- RC4 可识别 Larp、VODKA、Darner 和 VIctory 的[原生模组目录](docs/RUNNERS.md)。同一进程只让首个符合条件的 RC4 副本自动启动。插件可[按运行器选择版本](docs/MANIFESTS.md#build-and-runner-variants)，SHVI 接口保持 ABI 1.18。
- 日志会记录第 1 和第 120 次完成的剧情回调。可选的 [SessionProbe 自检插件](sdk/examples/native/README.md#check-an-offline-session)会验证脚本能否暂停并恢复，以及游戏计时器是否前进。[SDK 检查工具](docs/CHECKER.md#check-a-runner)新增 `--runner` 参数。
- [RC4 测试](docs/VALIDATION.md)使用隔离的 Windows 测试进程和模拟游戏数据。四类运行器均未完成 RC4 游戏内实测，游戏版本仍限 Scarlett 1.0.2.1。

## 下载 RC3

| 适用人群 | 下载 | 包内内容 |
| --- | --- | --- |
| **普通玩家** | [ScriptViceHookVI-Runtime.zip](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/download/v2.0.0-rc.3/ScriptViceHookVI-Runtime.zip) | 仅含 `ScriptHookVI.dll`。安装模组先下载这个包。 |
| **模组开发者** | [ScriptViceHookVI-SDK.zip](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/download/v2.0.0-rc.3/ScriptViceHookVI-SDK.zip) | SHVI 1.18 头文件、x64 导入库、NativeDB、6 个 C++ 示例、已编译的 Lua 和 C# 桥接插件，以及离线工具。 |

[2.0.0-rc.3 预发行说明与 SHA-256 校验值](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/tag/v2.0.0-rc.3) · [安装与升级](#安装与升级) · [测试记录](docs/VALIDATION.md)

**兼容范围** · 目前仅支持 Scarlett 1.0.2.1（构建号 `1794606036`）。GTA V 的 ASI 无法直接使用。每个 ASI 都会在 Larp 进程内执行原生代码，请只安装来源可信的插件。

## RC3 主要功能

- **插件版本匹配。** 加载器根据[插件清单](docs/MANIFESTS.md)选择适配当前游戏版本的插件，检查依赖项，并在日志中说明冲突原因。[SDK 检查工具](docs/CHECKER.md)可从 Larp 配置（`--larp`）或游戏可执行文件（`--title`）识别版本，无需启动游戏。
- **Lua 和 C# 脚本。** 每个[桥接插件](docs/SCRIPTING.md)最多运行 16 个脚本，支持延迟回调、实体计数和屏幕通知。某个脚本在启动或逐帧运行时出错，桥接插件会停用该脚本并记录名称。
- **VISE 插件。** 支持 [VISE 1.4 的部分接口](docs/VISE.md)，包括跨插件事件、协程、HUD 绘制和按键回调。要启用兼容的 VISE 插件，请在清单中指定 `"api": "vise"`。同一插件只交给一个宿主加载。
- **资源包。** [资源工具](docs/PACKS.md)可检查依赖、冲突和 SHA-256 校验值。插件可通过 [`shvi.mount`](docs/MOUNT.md) 读取已校验的人物、车辆和地图文件。游戏引擎要加载这些文件，仍需 VISE-VFS 等独立挂载工具。
- **DUET 人物编辑器。** [DUET 检查工具](docs/DUET.md)可发现文件缺失、加载器重复和人物包冲突。加载器和宿主检查已通过隔离测试，尚未在游戏内验证 F8 打开编辑器和切换人物。

**离线测试** · RC3 通过了 31 项主测试和 4 项脚本测试。测试宿主在 15 分钟内完成 180 次启停。[3 个公开 VISE 示例](docs/THIRD_PARTY_TESTS.md)按 ABI 1.0 至 1.4 编译，13 种组合均通过运行测试。RC3 尚未在游戏内实测。

## 安装与升级

1. 关闭 Larp。升级时，先把旧 DLL 备份到 `mods` 目录之外，保留现有插件和配置。
2. 把玩家包里的 `ScriptHookVI.dll` 解压到 `Larp/mods`。注意 `mods` 和 `bin` 是同级目录。
3. 把兼容的 x64 ASI 及其配套文件放进 `Larp/mods/ScriptHookVI/plugins`。目录不存在时可以自行创建。
4. 启动离线剧情模式。打开 `Larp/mods/ScriptHookVI/shvi.log`，查看运行库版本和每个插件的加载结果。

```text
Larp/
├── bin/
│   └── larp.exe
└── mods/
    ├── ScriptHookVI.dll
    └── ScriptHookVI/
        ├── plugins/
        │   └── YourPlugin.asi
        └── shvi.log
```

没有安装插件时，运行库默认保持空闲。如果只有旧目录 `mods/shvi/plugins` 中存在 ASI，运行库会使用旧目录，日志写入 `mods/shvi/shvi.log`。每次启动只会加载一个目录。

如果模组需要脚本桥接插件，请按[桥接插件安装指南](docs/SCRIPTING.md#install)从 SDK 中复制所需文件。C# 桥接插件需要 Windows x64 版 .NET 10 运行时。

## 安装模组后无法启动

- **临时停用全部插件。** 关闭 Larp，在 `Larp/mods/ScriptHookVI` 下创建空文件 `safe_mode.on`，留意 Windows 是否自动加上了 `.txt`。下次启动时，ScriptViceHookVI 会跳过自己的插件和游戏钩子。将文件改名为 `safe_mode.off` 并重启即可恢复。
- **停用单个插件。** 以 `Compass.asi` 为例，将同目录的 `Compass.shvi.json` 中的 `enabled` 设为 `false`，保留其他设置。如果文件不存在，创建它并写入 `{"enabled": false}`，然后重启 Larp。
- **查明缺少的依赖。** 从日志中第一条相关的 `skipped` 记录开始排查。[插件清单指南](docs/MANIFESTS.md) 解释了版本检查、加载顺序和冲突处理。插件目录存在清单时会关闭热重载，修改后需要重启。

## 开发模组

按照 [SDK 入门指南](docs/SDK.md)构建 `Hello.asi`，它会在进入游戏后的第一个有效帧写入一条日志。更多示例见 [C++ 示例目录](sdk/examples/native)。其中 [MountReader](sdk/examples/native/MountReader.cpp) 演示如何读取已校验的文件，[VisePulse](sdk/examples/native/VisePulse.cpp) 演示如何发送延迟事件。

- [插件指南](docs/PLUGINS.md)介绍原生函数调用、实体查询、输入和绘制。RC3 保留了 SHVI 1.18 C ABI。
- 通过[可选服务](docs/SERVICES.md)查询宿主能力、排查插件加载问题并协调快捷键占用。插件之间可以通过[只读数据包](docs/RESOURCES.md)按名称共享文件。
- [兼容性调查](docs/SURVEY.md)列出了 32 个 ASI 的静态检查结果。仅凭入口匹配无法确认模组能在游戏内运行。

## 从源码构建并测试

在 x64 MSVC 开发者终端中运行以下命令。需要 Windows SDK、CMake 3.24 或更高版本、Ninja 和 Python 3.10 或更高版本。运行库构建和核心测试可以离线完成，无需安装游戏。

```powershell
cmake --preset release
cmake --build --preset release
python -B tools/verify_package.py build/release/ScriptHookVI.dll
python -B tools/package_release.py

cmake --preset test
cmake --build --preset test
ctest --preset test
```

要在 SDK 中加入编译好的桥接插件，请按[脚本构建说明](docs/SCRIPTING.md)分别构建到 `build/release/lua` 和 `build/release/csharp`。要加入可选自检插件，请把 [C++ 示例](sdk/examples/native/README.md)构建到 `build/release/native`。测试通过后运行 `python -B tools/package_release.py --bridges --probe`。省略这两个参数时，SDK 只包含示例源码。

DLL 位于 `build/release`。打包工具会核对内嵌源码、许可证和原生函数数据库，再将两个 ZIP 写入 `dist/`。模块分工与构建输入见[架构说明](docs/ARCHITECTURE.md)。

## 许可

运行库采用 [GPL-3.0-or-later](LICENSE) 许可。GTA VI NativeDB 保留原始数据，采用 [CC BY 4.0](data/LICENSE) 许可。署名和第三方许可见 [NOTICE.txt](NOTICE.txt)。

本项目与 Rockstar Games 及 Take-Two Interactive 无隶属关系。游戏名称及商标归各自的权利人所有。
