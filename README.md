# ScriptViceHookVI

**English** · [Simplified Chinese](README.zh-CN.md)

**Sole project author** · [SpiderMan-Park](https://github.com/SpiderMan-Park)

A Windows x64 runtime for GTA VI story-mode plugins under Larp. Build one file, **`ScriptHookVI.dll`**, to run compatible ASI scripts, call game natives, read world entities and draw through Direct3D 12.

[Build](#build) · [Install](#install) · [Plugin guide](docs/PLUGINS.md) · [Architecture](docs/ARCHITECTURE.md) · [Validation](docs/VALIDATION.md)

| Component | Supported target |
| --- | --- |
| Runtime | `0.8.1.2` · community prerelease |
| Host tested | Larp 1.3.0 on Windows x64 |
| Title profile | Scarlett `1.0.2.1` · build key `1794606036` |
| Plugin API | SHVI C ABI `1.18` · SDK headers derived from `0.8.1` |
| Native catalog | 6,829 build-specific IDs, including two denied entries |

**Offline story mode only.** The DLL ships without a trainer or menu. It does not include the game, a launcher, a proxy DLL or GTA V plugin compatibility. Use only trusted plugins. An ASI runs native code inside the host process.

## Build

Use an **x64 Native Tools** shell with MSVC, the Windows SDK, CMake 3.24+, Ninja and Python 3.10+. All source dependencies are in this repository. No game installation or network connection is required to compile.

```powershell
cmake --preset release
cmake --build --preset release
python tools/verify_package.py build/release/ScriptHookVI.dll
```

The output is `build/release/ScriptHookVI.dll`. The verifier compares the embedded source, notices, licenses and native database with your checkout.

## Install

1. Close Larp. Copy `ScriptHookVI.dll` to its top-level `mods` folder, beside the `bin` folder.
2. Place compatible x64 plugins under `mods/ScriptHookVI/plugins`.
3. Start Larp in offline story mode. Read `mods/ScriptHookVI/shvi.log` for the active build and plugin status.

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

**An empty plugin folder is a valid installation.** By default, the runtime logs its idle state and leaves game callbacks uninstalled. Add an ASI and restart. If only the legacy `mods/shvi/plugins` directory contains ASIs, that directory and its adjacent log are used instead. The runtime selects one directory per session.

## Develop a plugin

Use the [C function table](sdk/include/shvi/shvi.h) for new plugins. It exposes script fibers, per-frame callbacks, native calls, entity queries, HUD text, input and rendering. Entity references occupy 16 bytes. Use the [plugin guide](docs/PLUGINS.md) for a minimal example and callback restrictions.

The catalog records how each name was identified. A bound ID establishes a handler match for this build. It does not certify the name, argument layout or behavior of every entry.

## Run offline tests

```powershell
cmake --preset test
cmake --build --preset test
ctest --preset test
```

The suite includes a simulated host, API and lifetime checks, a native catalog fixture, Windows WARP rendering tests and a source archive audit. See [validation and limits](docs/VALIDATION.md) for the separate in-game results.

## Project ownership

**[SpiderMan-Park](https://github.com/SpiderMan-Park) is the sole author, owner and maintainer of [ScriptViceHookVI](https://github.com/SpiderMan-Park/ScriptViceHookVI), an independent project.**

The [initial commit](https://github.com/SpiderMan-Park/ScriptViceHookVI/tree/140f621c0e59601f1a8de1432858e0c0aad3ee4c) preserves the source embedded in the tested DLL. The main branch separates dependencies from the SDK, adds a standalone test build and unifies version reporting.

## Code, data and licenses

- The runtime includes code from ScriptHook VI 0.8.1 and is licensed under [GPL-3.0-or-later](LICENSE).
- The unchanged GTA VI NativeDB is credited to the ScriptHook VI contributors under [CC BY 4.0](data/LICENSE).
- [NOTICE.txt](NOTICE.txt) records the source revision and the licenses for Dear ImGui, MinHook and the VISE header.

This independent project is unaffiliated with Rockstar Games or Take-Two Interactive. All game names and trademarks belong to their respective owners.
