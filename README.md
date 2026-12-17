# ScriptViceHookVI

**English** · [Simplified Chinese](README.zh-CN.md)

**ScriptViceHookVI** loads ASI plugins for GTA VI story mode under Larp on Windows x64. Plugins use `ScriptHookVI.dll` to run scripts, call game natives, query entities and draw with Direct3D 12.

[Build](#build) · [Install](#install) · [Plugin guide](docs/PLUGINS.md) · [Architecture](docs/ARCHITECTURE.md) · [Validation](docs/VALIDATION.md)

| Component | Supported target |
| --- | --- |
| Runtime | `0.8.1.2` · community prerelease |
| Host tested | Larp 1.3.0 on Windows x64 |
| Title profile | Scarlett `1.0.2.1` · build key `1794606036` |
| Plugin API | SHVI C ABI `1.18` · SDK headers derived from `0.8.1` |
| Native catalog | 6,829 build-specific IDs, including two denied entries |

**Offline story mode only.** The runtime does not include a trainer or support GTA V plugins. Only install plugins you trust. ASI plugins run native code inside the host process.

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

## License

ScriptViceHookVI is licensed under [GPL-3.0-or-later](LICENSE). The GTA VI NativeDB is distributed unchanged under [CC BY 4.0](data/LICENSE). See [NOTICE.txt](NOTICE.txt) for credits and third-party licenses.

This independent project is unaffiliated with Rockstar Games or Take-Two Interactive. All game names and trademarks belong to their respective owners.
