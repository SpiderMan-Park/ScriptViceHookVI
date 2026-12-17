# ScriptViceHookVI

[English](README.md) · **简体中文**

在 Windows x64 上用 Larp 玩 GTA VI 离线剧情时，ScriptViceHookVI 可以加载 ASI 模组。运行库只有一个 DLL，想用什么模组就另外安装什么模组。

[**下载已发布的 RC1 玩家包**](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/download/v2.0.0-rc.1/ScriptViceHookVI-Runtime.zip) · [下载 RC1 开发者 SDK](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/download/v2.0.0-rc.1/ScriptViceHookVI-SDK.zip) · [2.0.0-rc.1 发布说明和校验值](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/tag/v2.0.0-rc.1)

**当前源码为 2.0.0-rc.3 开发版。** RC3 已通过离线测试。此前 RC1 的游戏实测环境为 Larp 1.3.0 和 Scarlett 1.0.2.1（构建号 `1794606036`）。其他游戏版本尚无经过验证的适配。GTA V 的 ASI 无法直接使用。插件会在 Larp 进程内执行原生代码，请只安装可信来源的模组。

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

运行库不含修改器或内置菜单。没有安装插件时，它默认保持空闲。如果只有旧目录 `mods/shvi/plugins` 中存在 ASI，运行库会使用旧目录，日志写入 `mods/shvi/shvi.log`。每次启动只会加载一个目录。

## 安装模组后无法启动

- **临时停用全部插件。** 关闭 Larp，在 `Larp/mods/ScriptHookVI` 下创建空文件 `safe_mode.on`，留意 Windows 是否自动加上了 `.txt`。下次启动时，ScriptViceHookVI 会跳过自己的插件和游戏钩子。将文件改名为 `safe_mode.off` 并重启即可恢复。
- **停用单个插件。** 以 `Compass.asi` 为例，将同目录的 `Compass.shvi.json` 中的 `enabled` 设为 `false`，保留其他设置。如果文件不存在，创建它并写入 `{"enabled": false}`，然后重启 Larp。
- **查明缺少的依赖。** 从日志中第一条相关的 `skipped` 记录开始排查。[插件清单指南](docs/MANIFESTS.md) 解释了版本检查、加载顺序和冲突处理。插件目录存在清单时会关闭热重载，修改后需要重启。

## 开发模组

从 [SDK 入门指南](docs/SDK.md) 开始，编写一个进入游戏后打印第一条日志的插件。所有示例都在 SDK 包中。玩家单独使用运行库时，无需安装编译器或脚本环境。

| 目标 | 文档 |
| --- | --- |
| 使用 SHVI 1.18 C 接口、原生函数、实体查询、输入和绘制 | [插件指南](docs/PLUGINS.md) · [C++ 示例](sdk/examples/native) |
| 查询宿主能力、排查加载失败、协调快捷键占用 | [可选服务](docs/SERVICES.md) |
| 让多个插件按名称读取共享文件 | [只读数据包](docs/RESOURCES.md) |
| 通过 DLL 直接读取校验过的人物、车辆和地图文件 | [只读挂载服务](docs/MOUNT.md) |
| 使用 VISE 插件事件、协程、HUD 绘制和按键回调 | [VISE 1.4 支持范围](docs/VISE.md) · [样例测试](docs/THIRD_PARTY_TESTS.md) |
| 使用 Lua 和 C# 多脚本、延迟回调、实体计数和通知 | [脚本示例](docs/SCRIPTING.md) |
| 检查 DUET 安装、导入角色数据、准备独立资源目录 | [DUET 预检](docs/DUET.md) · [资源工具](docs/PACKS.md) |
| 检查模组压缩包，查看 32 个 ASI 的静态检查结果 | [兼容性记录](docs/SURVEY.md) |
| 离线检查 ASI 或查找原生函数 | [检查工具](docs/CHECKER.md) |

2.0 保留了 SHVI 1.18 的函数表，新服务独立管理版本。VISE 客座插件需要显式启用，目前只支持部分接口。数据包供插件读取，无法直接替换游戏资源，也不提供 VISE-VFS。具体测试组合见[验证记录与已知限制](docs/VALIDATION.md)。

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

要在 SDK 中加入编译好的桥接插件，请按[脚本构建说明](docs/SCRIPTING.md)分别构建到 `build/release/lua` 和 `build/release/csharp`。测试通过后运行 `python -B tools/package_release.py --bridges`。省略这个参数时，SDK 只包含示例源码。

DLL 位于 `build/release`。打包工具会核对内嵌源码、许可证和原生函数数据库，再将两个 ZIP 写入 `dist/`。模块分工与构建输入见[架构说明](docs/ARCHITECTURE.md)。

## 许可

运行库采用 [GPL-3.0-or-later](LICENSE) 许可。GTA VI NativeDB 保留原始数据，采用 [CC BY 4.0](data/LICENSE) 许可。署名和第三方许可见 [NOTICE.txt](NOTICE.txt)。

本项目与 Rockstar Games 及 Take-Two Interactive 无隶属关系。游戏名称及商标归各自的权利人所有。
