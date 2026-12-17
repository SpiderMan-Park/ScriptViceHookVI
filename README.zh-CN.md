# ScriptViceHookVI

[English](README.md) · **简体中文**

**项目唯一作者** · [SpiderMan-Park](https://github.com/SpiderMan-Park)

这是供 Windows x64 上的 Larp 使用的 GTA VI 单机剧情模式插件运行库。编译后只需部署一个 **`ScriptHookVI.dll`**，兼容的 ASI 插件就能运行脚本、调用游戏原生函数、读取世界实体，并通过 Direct3D 12 绘制界面。

[编译](#编译) · [安装](#安装) · [插件开发指南](docs/PLUGINS.md) · [架构说明](docs/ARCHITECTURE.md) · [验证记录](docs/VALIDATION.md)

| 项目 | 支持范围 |
| --- | --- |
| 运行库 | `0.8.1.2`，社区预发布版 |
| 已测试宿主 | Windows x64 上的 Larp 1.3.0 |
| 游戏版本 | Scarlett `1.0.2.1`，构建标识 `1794606036` |
| 插件接口 | SHVI C ABI `1.18`，SDK 头文件基于 `0.8.1` |
| 原生函数表 | 当前构建共 6,829 个 ID，其中 2 项禁用 |

**仅供离线剧情模式使用。** DLL 不含修改器或菜单。仓库不提供游戏文件、启动器或代理 DLL，也不支持直接加载 GTA V 的插件。ASI 会在宿主进程内执行原生代码，请只使用来源可信的插件。

## 编译

打开 **x64 Native Tools** 命令行，使用 MSVC、Windows SDK、CMake 3.24 或更新版本、Ninja，以及 Python 3.10 或更新版本。仓库已包含编译依赖的源码，无需安装游戏或联网下载依赖。

```powershell
cmake --preset release
cmake --build --preset release
python tools/verify_package.py build/release/ScriptHookVI.dll
```

生成文件位于 `build/release/ScriptHookVI.dll`。验证工具会逐项比对 DLL 内嵌的源码、声明、许可证和原生函数表。

## 安装

1. 关闭 Larp。找到与 `bin` 同级的 `mods` 文件夹，把 `ScriptHookVI.dll` 放进去。
2. 把兼容的 x64 插件放在 `mods/ScriptHookVI/plugins` 目录。
3. 通过 Larp 启动离线剧情模式。打开 `mods/ScriptHookVI/shvi.log` 查看运行库识别的游戏版本和插件状态。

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

**插件目录为空时，钩子默认待命。** 日志会记录这一状态，此时不会安装游戏回调。加入 ASI 后重启即可。如果只有旧目录 `mods/shvi/plugins` 包含 ASI，运行库会改用旧目录，并把日志放在它的上一级目录。每次启动只加载一个插件目录。

## 开发插件

新插件建议使用 [C 函数表](sdk/include/shvi/shvi.h)。它提供脚本协程、逐帧回调、原生函数调用、实体查询、HUD 文本、输入和渲染接口。实体引用占 16 字节。最小示例和回调限制详见[插件开发指南](docs/PLUGINS.md)。

函数表保留了每个名称的识别依据。ID 成功绑定表示它与当前游戏版本中的处理函数匹配。函数名、参数布局和实际行为仍需按使用场景验证。

## 离线测试

```powershell
cmake --preset test
cmake --build --preset test
ctest --preset test
```

测试涵盖模拟宿主、接口与模块生命周期、原生函数表、Windows WARP 渲染和内嵌源码包。实机测试结果和适用范围见[验证记录](docs/VALIDATION.md)。

## 项目归属

**[SpiderMan-Park](https://github.com/SpiderMan-Park) 是独立项目 [ScriptViceHookVI](https://github.com/SpiderMan-Park/ScriptViceHookVI) 的唯一作者、所有者和维护者。**

[首次提交](https://github.com/SpiderMan-Park/ScriptViceHookVI/tree/140f621c0e59601f1a8de1432858e0c0aad3ee4c) 保存了实测 DLL 内嵌的原始源码。主分支将依赖与 SDK 分开，提供独立测试构建，并统一了各处的版本信息。

## 代码、数据与许可

- 运行库包含来自 ScriptHook VI 0.8.1 的代码，采用 [GPL-3.0-or-later](LICENSE) 许可。
- GTA VI NativeDB 由 ScriptHook VI 贡献者提供，保留原始数据，采用 [CC BY 4.0](data/LICENSE) 许可。
- [NOTICE.txt](NOTICE.txt) 记录了源码版本以及 Dear ImGui、MinHook 和 VISE 头文件的许可信息。

本项目与 Rockstar Games 和 Take-Two Interactive 无隶属关系。游戏名称及商标归各自权利人所有。
