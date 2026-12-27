# ScriptViceHookVI

**English** · [Simplified Chinese](README.zh-CN.md)

ScriptViceHookVI loads native `.asi` plugins for **GTA VI offline story mode** on Windows x64. On Larp it can also load supported loose game assets. The runtime ships as one DLL. Choose your own mods.

## RC12 source snapshot

The current source tree targets x64 MSVC and the 1794606036 offline build. Its native ABI remains SHVI 1.18. VISE 1.10 registration, optional services and 178 direct-import entries are included. The 351-name ViceHook table is a compatibility reference. Some operations are conditional on host support. Use the official ViceHook distribution for plugins that require it.

Run the focused offline checks from the checkout using an existing writable scratch folder.

    powershell.exe -NoProfile -File .\tests\rc12\Verify.ps1 -Scratch $env:TEMP

The tests include software D3D12 WARP checks. No in-game validation is implied. Group composition is exercised in an isolated rendering test. The in-game overlay in this snapshot still applies alpha per primitive, so overlapping translucent groups can differ from the reference. Keep any existing asset and preference directories when removing this host.

## Local RC8 build

Five individually discoverable story operations extend the existing ABI. Opening speed, wallet capacity, snow level, parent-specific inventory slot queries and single-item delivery are optional. This build has no trainer dependency. See [story.h](sdk/include/shvi/story.h).

The local 2.0.0-rc.8 candidate keeps ABI 1.18. It adds an [optional toolkit](sdk/include/shvi/toolkit.h) for per-key input, entity creation, weapon grants, vehicle plate text and tagged subtitles. [Service contract](docs/SDK.md) · [RC5 story services](docs/RC5.md). Public links below still refer to GameMount.4.

RC7 adds independent plugin pages, game controls, inventory and story helpers, overlay primitives, dynamic textures and local WAV sound. See [the SDK contract](docs/SDK.md#rc7-services) for limits.

## Download GameMount.4

| For | Download | Contents |
| --- | --- | --- |
| **Players** | [ScriptViceHookVI-Runtime.zip](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/download/v2.0.0-rc.4.gamemount.4/ScriptViceHookVI-Runtime.zip) | Just `ScriptHookVI.dll`. Start here to install mods. |
| **Mod authors** | [ScriptViceHookVI-SDK.zip](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/download/v2.0.0-rc.4.gamemount.4/ScriptViceHookVI-SDK.zip) | SHVI 1.18 headers, x64 import library, NativeDB, seven C++ examples, Lua and C# bridges, the optional SessionProbe plugin and offline tools. |

[2.0.0-rc.4.gamemount.4 prerelease notes and SHA-256 checksums](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/tag/v2.0.0-rc.4.gamemount.4) · [Installation](#install-or-upgrade) · [Test results](docs/VALIDATION.md)

**Game version** · GameMount.4 recognizes only **Scarlett 1.0.2.1** (build `1794606036`). This version identifies the game executable `game_scarlett_master.exe`. Each Windows runner has its own version number. GTA V ASIs are incompatible.

## What's new in GameMount.4

- **Direct ASI loading.** Drop a compatible x64 `.asi` into `ScriptHookVI/plugins` and restart. Native SHVI plugins can run without a sidecar, an editor or an external VISE installation.
- **Loose game assets on Larp.** Put supported files in `ScriptHookVI/assets/ModName/stream` or `platform`. Resource mods can run without an ASI. See [supported formats and examples](docs/GAME_MOUNT.md).
- **Conflict handling.** Identical platform tables share one redirect. If table contents differ or a stream name is already in use, the loader skips the later mod folder and logs the reason in `shvi.log`.

**Test coverage** · 41 offline tests and four scripting tests passed. A bare ASI ran for two sessions of 300 simulated ticks. Windows permissions prevented one symlink subtest. Live gameplay for this build remains unverified. See [test results](docs/VALIDATION.md).

## Other features

- **Dependencies and conflicts.** The loader uses [manifests](docs/MANIFESTS.md) to select a plugin variant for the current build, check dependencies and log conflicts. The [SDK checker](docs/CHECKER.md) can detect the build from your Larp configuration (`--larp`) or the game executable (`--title`) without launching the game.
- **Lua and C# scripts.** Each [optional bridge](docs/SCRIPTING.md) runs up to 16 scripts with delayed callbacks, entity counts and on-screen notifications. If a script fails at startup or during a tick, the bridge disables that script and logs its name.
- **VISE plugins.** The [VISE 1.4 guest subset](docs/VISE.md) supports cross-plugin events, cooperative scripts, HUD drawing and key callbacks. Enable a compatible guest with `"api": "vise"` in its manifest. Use only one host per plugin.
- **Runner support.** The loader recognizes [native mod directories](docs/RUNNERS.md#choose-one-directory) for Larp, VODKA, Darner and VIctory. Direct game asset loading currently targets Larp only.

## Install or upgrade

1. Close your runner. Choose **one** [native mod directory](docs/RUNNERS.md#choose-one-directory) and make sure the runner allows native DLL mods. The example below uses `Larp/mods`.
2. Back up your old DLL outside that directory. Extract `ScriptHookVI.dll` from the player ZIP into the selected directory. Keep your plugins and settings.
3. Put trusted x64 ASIs in `ScriptHookVI/plugins`. On Larp, give each loose resource mod its own folder inside `ScriptHookVI/assets`. Create only the folders you use.
4. Start offline story mode. Check `ScriptHookVI/shvi.log` for the detected runner, runtime version and plugin results.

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

With no plugins or loose mods, the runtime stays idle by default. If only the legacy `mods/shvi/plugins` directory contains ASIs, the runtime uses that directory and writes `mods/shvi/shvi.log`. It selects one directory per run.

For a mod that requires a script bridge, follow the [bridge installation guide](docs/SCRIPTING.md#install). Copy only the required files from the SDK. The C# bridge requires the Windows x64 .NET 10 runtime.

## If a mod prevents startup

- **Skip all plugins.** Close your runner and create an empty file named `safe_mode.on` inside `ScriptHookVI`. Check that Windows did not append `.txt`. On restart, ScriptViceHookVI skips its plugins and game hooks. Rename the file to `safe_mode.off` to resume on the following start.
- **Disable one mod.** Close the runner, move the ASI or its resource folder outside the mod directory and restart.
- **Find a missing dependency.** Check the first relevant `skipped` entry in the log. The [manifest guide](docs/MANIFESTS.md) explains version checks, provider order and conflicts. Restart after changes. A manifest in the plugins folder disables hot reload.

## Develop a mod

Follow the [SDK guide](docs/SDK.md) to build `Hello.asi`. It writes one line to the log on the first gameplay tick. The [C++ examples](sdk/examples/native) also include [MountReader](sdk/examples/native/MountReader.cpp) for verified file reads and [VisePulse](sdk/examples/native/VisePulse.cpp) for deferred events.

- The [plugin guide](docs/PLUGINS.md) covers native calls, entities, input and rendering. This build preserves the SHVI 1.18 C ABI.
- [Optional services](docs/SERVICES.md) expose host capabilities, plugin diagnostics and shared key claims. [Read-only data packs](docs/RESOURCES.md) let plugins share named files.
- The [compatibility survey](docs/SURVEY.md) lists static inspection results for 32 ASIs. A matching entry point alone cannot establish that a mod runs in game.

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

To include prebuilt scripting bridges, follow the [bridge build guide](docs/SCRIPTING.md) with output folders `build/release/lua` and `build/release/csharp`. To include the optional diagnostic ASI, build the [native examples](sdk/examples/native/README.md) in `build/release/native`. After testing, use `python -B tools/package_release.py --bridges --probe`. Omitting both flags produces a source-only set of examples.

The DLL is in `build/release`. The packager checks the embedded source, licenses and catalog, then writes both ZIPs to `dist/`. See [architecture](docs/ARCHITECTURE.md) for the module boundaries and build inputs.

## License

The runtime is licensed under [GPL-3.0-or-later](LICENSE). The unchanged GTA VI NativeDB is distributed under [CC BY 4.0](data/LICENSE). See [NOTICE.txt](NOTICE.txt) for attribution and third-party licenses.

This project is unaffiliated with Rockstar Games or Take-Two Interactive. Game names and trademarks belong to their respective owners.
