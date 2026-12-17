# ScriptViceHookVI

**English** · [Simplified Chinese](README.zh-CN.md)

Load ASI mods for GTA VI offline story mode under Larp on Windows x64. The runtime fits in one DLL. Install the plugins you want separately.

[**Published RC1 runtime**](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/download/v2.0.0-rc.1/ScriptViceHookVI-Runtime.zip) · [RC1 SDK](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/download/v2.0.0-rc.1/ScriptViceHookVI-SDK.zip) · [2.0.0-rc.1 release notes and checksums](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/tag/v2.0.0-rc.1)

**2.0.0-rc.3 development build.** RC3 passed offline tests. The separate RC1 in-game run used Larp 1.3.0 and Scarlett 1.0.2.1 (build `1794606036`). Other title builds have no verified profile. GTA V ASIs are incompatible. Only use trusted mods. Each ASI runs native code inside Larp.

## Install or upgrade

1. Close Larp. If upgrading, back up the existing DLL outside `mods`. Keep your plugins and settings.
2. Extract `ScriptHookVI.dll` from the runtime ZIP to `Larp/mods`. The `mods` and `bin` folders sit next to each other.
3. Put compatible x64 ASIs and their supplied files in `Larp/mods/ScriptHookVI/plugins`. Create the folder if needed.
4. Start offline story mode. Check `Larp/mods/ScriptHookVI/shvi.log` for the runtime version and the result for each plugin.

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

The runtime has no trainer or built-in menu. With no plugins it stays idle by default. If only the legacy `mods/shvi/plugins` directory contains ASIs, the runtime uses that directory and writes `mods/shvi/shvi.log`. It selects one directory per run.

## If a mod prevents startup

- **Skip all plugins.** Close Larp and create an empty file named `safe_mode.on` inside `Larp/mods/ScriptHookVI`. Check that Windows did not append `.txt`. On restart, ScriptViceHookVI skips its plugins and game hooks. Rename the file to `safe_mode.off` to resume on the following start.
- **Disable one plugin.** For `Compass.asi`, set `"enabled": false` in the adjacent `Compass.shvi.json`, keeping the other settings. If the file does not exist, create it with `{"enabled": false}`. Restart Larp.
- **Find a missing dependency.** Check the first relevant `skipped` entry in the log. The [manifest guide](docs/MANIFESTS.md) explains version checks, provider order and conflicts. Restart after changes. A manifest in the plugins folder disables hot reload.

## Develop a mod

The [SDK guide](docs/SDK.md) starts with a plugin that logs one line on the first gameplay tick. The SDK ZIP includes all examples. The player runtime needs neither a compiler nor a scripting runtime by itself.

| Goal | Guide |
| --- | --- |
| Use the SHVI 1.18 C ABI, native calls, entities, input or rendering | [Plugin guide](docs/PLUGINS.md) · [C++ examples](sdk/examples/native) |
| Check capabilities, diagnose loading and reserve a shared key | [Optional services](docs/SERVICES.md) |
| Share named files with other plugins | [Read-only data packs](docs/RESOURCES.md) |
| Read verified loose files directly from the DLL | [Mount service](docs/MOUNT.md) |
| Use VISE guest events, fibers, HUD drawing or key callbacks | [VISE 1.4 subset](docs/VISE.md) · [Sample tests](docs/THIRD_PARTY_TESTS.md) |
| Use the optional Lua and C# bridges for multiple scripts, timers, counters and notifications | [Scripting examples](docs/SCRIPTING.md) |
| Check a DUET installation, import characters or stage loose files | [DUET preflight](docs/DUET.md) · [Pack tools](docs/PACKS.md) |
| Inspect ASI packages and review results from 32 binaries | [Compatibility survey](docs/SURVEY.md) |
| Inspect an ASI without running it or look up a native | [Offline checker](docs/CHECKER.md) |

Version 2.0 keeps the SHVI 1.18 table and adds separately versioned services. VISE guest support is opt-in and limited to a subset. Packs supply data to cooperating plugins. They do not replace game archives or provide VISE-VFS. See [validation and known limits](docs/VALIDATION.md) for the tested combinations.

## Build and test

Use an x64 MSVC developer shell with the Windows SDK, CMake 3.24+, Ninja and Python 3.10+. Building the runtime and running the core tests requires no game installation or network access.

```powershell
cmake --preset release
cmake --build --preset release
python -B tools/verify_package.py build/release/ScriptHookVI.dll
python -B tools/package_release.py

cmake --preset test
cmake --build --preset test
ctest --preset test
```

To include prebuilt scripting bridges, follow the [bridge build guide](docs/SCRIPTING.md) with output folders `build/release/lua` and `build/release/csharp`. Run `python -B tools/package_release.py --bridges` after both tests pass. Without the flag the SDK contains source examples only.

The DLL is in `build/release`. The packager checks the embedded source, licenses and catalog, then writes both ZIPs to `dist/`. See [architecture](docs/ARCHITECTURE.md) for the module boundaries and build inputs.

## License

The runtime is licensed under [GPL-3.0-or-later](LICENSE). The unchanged GTA VI NativeDB is distributed under [CC BY 4.0](data/LICENSE). See [NOTICE.txt](NOTICE.txt) for attribution and third-party licenses.

This project is unaffiliated with Rockstar Games or Take-Two Interactive. Game names and trademarks belong to their respective owners.
