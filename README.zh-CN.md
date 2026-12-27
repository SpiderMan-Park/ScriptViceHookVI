# ScriptViceHookVI

[English](README.md) · **简体中文**

ScriptViceHookVI 为 Windows x64 上的 **GTA VI 离线剧情模式**加载原生 `.asi` 插件，也支持在 Larp 上直接加载部分游戏资源。玩家包只有一个 DLL，模组按需另装。

## RC12 源码快照

本次保存的是 Windows x64、离线构建 1794606036 的开发源码。原生接口保持 SHVI 1.18，新增 VISE 1.10 注册和可选服务。351 项是对照目录，独立转接层包含 178 个同名入口，部分操作还受运行环境限制。需要官方 ViceHook 的插件应使用其原装发行包。

在已安装 MSVC、Windows SDK 的电脑上，可以从仓库根目录运行专项离线检查。

    powershell.exe -NoProfile -File .\tests\rc12\Verify.ps1 -Scratch $env:TEMP

测试包含 D3D12 WARP 离屏检查，未验证实机效果。遮罩整组合成只在独立测试中验证。本次保存的游戏绘制路径仍对每个图元单独应用透明度，重叠时可能出现色差。移除本宿主时请保留个人资源和偏好文件夹。

## 本地 RC8 候选版

新增开场快进、现金上限、积雪强度、库存部件槽位查询和指定槽位提交五个可选调用。插件按需查询，钩子单独运行。详见 [story.h](sdk/include/shvi/story.h)。

2.0.0-rc.8 保留 ABI 1.18。新增[可选工具接口](sdk/include/shvi/toolkit.h)，支持按键单独拦截、生成车辆和物件、发放武器、车牌文字和带编号的字幕。[接口说明](docs/SDK.md) · [RC5 剧情接口](docs/RC5.zh-CN.md)。下方链接仍指向此前发布的 GameMount.4。

RC7 增加插件页面、手柄和鼠标、物品和账户操作、绘图、动态纹理与本地 WAV 音效。可用范围见 [SDK 接口说明](docs/SDK.md#rc7-services)。

## 下载 GameMount.4

| 适用人群 | 下载 | 包内内容 |
| --- | --- | --- |
| **普通玩家** | [ScriptViceHookVI-Runtime.zip](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/download/v2.0.0-rc.4.gamemount.4/ScriptViceHookVI-Runtime.zip) | 仅含 `ScriptHookVI.dll`。安装模组先下载这个包。 |
| **模组开发者** | [ScriptViceHookVI-SDK.zip](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/download/v2.0.0-rc.4.gamemount.4/ScriptViceHookVI-SDK.zip) | SHVI 1.18 头文件、x64 导入库、NativeDB、7 个 C++ 示例、Lua 和 C# 桥接插件、可选的 SessionProbe 自检插件及离线工具。 |

[2.0.0-rc.4.gamemount.4 预发行说明与 SHA-256 校验值](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/tag/v2.0.0-rc.4.gamemount.4) · [安装与升级](#安装与升级) · [测试记录](docs/VALIDATION.md)

**游戏版本** · GameMount.4 目前仅识别 **Scarlett 1.0.2.1**（构建号 `1794606036`）。这是游戏本体 `game_scarlett_master.exe` 的版本。各款 Windows 运行器有各自的版本号。GTA V 的 ASI 无法直接使用。

## GameMount.4 新功能

- **脚本插件直接加载。** 把兼容 SHVI 的 x64 `.asi` 放进 `ScriptHookVI/plugins`，下次启动即加载。普通插件无需配置文件、编辑器或外部 VISE。
- **资源模组独立加载。** 使用 Larp 时，把资源放进 `ScriptHookVI/assets/模组名/stream` 或 `platform`。可单独安装资源模组，无需配套 ASI。支持的文件类型见[资源加载指南](docs/GAME_MOUNT.md)。
- **冲突隔离。** 相同路径和内容的平台表只加载一次。如果同名表的内容不同，或流资源重名，钩子会跳过后一个模组目录，并在 `shvi.log` 中注明原因。

**测试范围** · 已通过 41 项离线测试和 4 项脚本测试。无配套文件的 ASI 在模拟时钟下完成两轮各 300 次回调。受 Windows 权限限制，跳过了一个符号链接子项。本版本尚未完成游戏内验收，详见[测试记录](docs/VALIDATION.md)。

## 其他功能

- **依赖与冲突。** 加载器根据[插件清单](docs/MANIFESTS.md)选择适配当前游戏版本的插件，检查依赖项，并在日志中说明冲突原因。[SDK 检查工具](docs/CHECKER.md)可从 Larp 配置（`--larp`）或游戏可执行文件（`--title`）识别版本，无需启动游戏。
- **Lua 和 C# 脚本。** 每个[桥接插件](docs/SCRIPTING.md)最多运行 16 个脚本，支持延迟回调、实体计数和屏幕通知。某个脚本在启动或逐帧运行时出错，桥接插件会停用该脚本并记录名称。
- **VISE 插件。** 支持 [VISE 1.4 的部分接口](docs/VISE.md)，包括跨插件事件、协程、HUD 绘制和按键回调。要启用兼容的 VISE 插件，请在清单中指定 `"api": "vise"`。同一插件只交给一个宿主加载。
- **运行器支持。** 支持识别 Larp、VODKA、Darner 和 VIctory 的[原生模组目录](docs/RUNNERS.md#choose-one-directory)。目前只有 Larp 支持上述资源目录。

## 安装与升级

1. 关闭运行器，确认已允许加载原生 DLL 模组。按[运行器目录表](docs/RUNNERS.md#choose-one-directory)选择**一个**模组目录。下图以 `Larp/mods` 为例。
2. 将旧 DLL 备份到该目录之外，保留现有插件和配置。把玩家包里的 `ScriptHookVI.dll` 解压到选定的目录。
3. 按需将可信的 x64 脚本模组放入 `ScriptHookVI/plugins`，将 Larp 资源模组放入 `ScriptHookVI/assets` 下的独立子目录。只需创建用到的目录。
4. 启动离线剧情模式。打开 `ScriptHookVI/shvi.log`，查看识别到的运行器、钩子版本和每个插件的加载结果。

```text
Larp/
├── bin/
│   └── larp.exe
└── mods/
    ├── ScriptHookVI.dll
    └── ScriptHookVI/
        ├── plugins/
        │   └── YourPlugin.asi
        ├── assets/
        │   └── Example/
        │       └── stream/
        │           └── example.zdd
        └── shvi.log
```

没有安装插件或资源模组时，运行库默认保持空闲。如果只有旧目录 `mods/shvi/plugins` 中存在 ASI，运行库会使用旧目录，日志写入 `mods/shvi/shvi.log`。每次启动只会加载一个目录。

如果模组需要脚本桥接插件，请按[桥接插件安装指南](docs/SCRIPTING.md#install)从 SDK 中复制所需文件。C# 桥接插件需要 Windows x64 版 .NET 10 运行时。

## 安装模组后无法启动

- **临时停用全部插件。** 关闭运行器，在 `ScriptHookVI` 下创建空文件 `safe_mode.on`，留意 Windows 是否自动加上了 `.txt`。下次启动时，ScriptViceHookVI 会跳过自己的插件和游戏钩子。将文件改名为 `safe_mode.off` 并重启即可恢复。
- **停用单个模组。** 关闭运行器，将对应的 ASI 或资源模组目录移到模组目录外，再重启。
- **查明缺少的依赖。** 从日志中第一条相关的 `skipped` 记录开始排查。[插件清单指南](docs/MANIFESTS.md) 解释了版本检查、加载顺序和冲突处理。插件目录存在清单时会关闭热重载，修改后需要重启。

## 开发模组

按照 [SDK 入门指南](docs/SDK.md)构建 `Hello.asi`，它会在进入游戏后的第一个有效帧写入一条日志。更多示例见 [C++ 示例目录](sdk/examples/native)。其中 [MountReader](sdk/examples/native/MountReader.cpp) 演示如何读取已校验的文件，[VisePulse](sdk/examples/native/VisePulse.cpp) 演示如何发送延迟事件。

- [插件指南](docs/PLUGINS.md)介绍原生函数调用、实体查询、输入和绘制。本版本保留了 SHVI 1.18 C ABI。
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
