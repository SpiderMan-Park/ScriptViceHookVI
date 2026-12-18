# ScriptViceHookVI

**English** · [Simplified Chinese](README.zh-CN.md)

ScriptViceHookVI loads `.asi` mods for **GTA VI offline story mode** on Windows x64. Install your mods separately. The runtime has no built-in trainer or menu.

## Download RC4

| For | Download | Contents |
| --- | --- | --- |
| **Players** | [ScriptViceHookVI-Runtime.zip](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/download/v2.0.0-rc.4/ScriptViceHookVI-Runtime.zip) | Just `ScriptHookVI.dll`. Start here to install mods. |
| **Mod authors** | [ScriptViceHookVI-SDK.zip](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/download/v2.0.0-rc.4/ScriptViceHookVI-SDK.zip) | SHVI 1.18 headers, x64 import library, NativeDB, seven C++ examples, Lua and C# bridges, the optional SessionProbe plugin and offline tools. |

[2.0.0-rc.4 prerelease notes and SHA-256 checksums](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/tag/v2.0.0-rc.4) · [Installation](#install-or-upgrade) · [Test results](docs/VALIDATION.md)

**Game version** · RC4 recognizes only **Scarlett 1.0.2.1** (build `1794606036`). This version identifies the game executable `game_scarlett_master.exe`. Each Windows runner has its own version number. GTA V ASIs are incompatible.

## What's new in RC4

- **Windows runners.** RC4 recognizes [native mod directories](docs/RUNNERS.md#choose-one-directory) for Larp, VODKA, Darner and VIctory. Only the first eligible RC4 copy starts automatically in each process.
- **Plugin selection.** The loader checks [runner requirements](docs/MANIFESTS.md#build-and-runner-variants) before checking for duplicate plugin IDs. Authors can ship variants with one ID and check them offline with [`inspect --runner`](docs/CHECKER.md#check-a-runner).
- **Session diagnostics.** The log records the first and 120th completed gameplay ticks. The optional [SessionProbe](docs/RUNNERS.md#check-one-session) in the SDK checks that scripts resume and the game clock advances.

**Test coverage** · RC4 passed 38 offline tests and four scripting tests. One file symlink subtest was skipped due to Windows permissions. The [tests](docs/VALIDATION.md) used isolated processes and simulated game sessions. Live gameplay remains unverified on all four runners.

## Other features

- **Dependencies and conflicts.** The loader uses [manifests](docs/MANIFESTS.md) to select a plugin variant for the current build, check dependencies and log conflicts. The [SDK checker](docs/CHECKER.md) can detect the build from your Larp configuration (`--larp`) or the game executable (`--title`) without launching the game.
- **Lua and C# scripts.** Each [optional bridge](docs/SCRIPTING.md) runs up to 16 scripts with delayed callbacks, entity counts and on-screen notifications. If a script fails at startup or during a tick, the bridge disables that script and logs its name.
- **VISE plugins.** The [VISE 1.4 guest subset](docs/VISE.md) supports cross-plugin events, cooperative scripts, HUD drawing and key callbacks. Enable a compatible guest with `"api": "vise"` in its manifest. Use only one host per plugin.
- **Resource packs.** The [pack tools](docs/PACKS.md) check dependencies, conflicts and SHA-256 hashes. Plugins can read staged character, vehicle and map files through [`shvi.mount`](docs/MOUNT.md). The game still needs a separate loader such as VISE-VFS to see those files.
- **DUET.** The [DUET checker](docs/DUET.md) flags missing files, duplicate loaders and character pack conflicts. The loader and host check passed in isolation. Opening the editor with F8 and switching characters in game remain unverified.

## Install or upgrade

1. Close your runner. Choose **one** [native mod directory](docs/RUNNERS.md#choose-one-directory) and make sure the runner allows native DLL mods. The example below uses `Larp/mods`.
2. Back up your old DLL outside that directory. Extract `ScriptHookVI.dll` from the player ZIP into the selected directory. Keep your plugins and settings.
3. Inside the same directory, place trusted x64 ASIs and their files in `ScriptHookVI/plugins`. Create the folder if needed. Each ASI executes native code in the runner.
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
        └── shvi.log
```

With no plugins the runtime stays idle by default. If only the legacy `mods/shvi/plugins` directory contains ASIs, the runtime uses that directory and writes `mods/shvi/shvi.log`. It selects one directory per run.

For a mod that requires a script bridge, follow the [bridge installation guide](docs/SCRIPTING.md#install). Copy only the required files from the SDK. The C# bridge requires the Windows x64 .NET 10 runtime.

## If a mod prevents startup

- **Skip all plugins.** Close your runner and create an empty file named `safe_mode.on` inside `ScriptHookVI`. Check that Windows did not append `.txt`. On restart, ScriptViceHookVI skips its plugins and game hooks. Rename the file to `safe_mode.off` to resume on the following start.
- **Disable one plugin.** For `Compass.asi`, set `"enabled": false` in the adjacent `Compass.shvi.json`, keeping the other settings. If the file does not exist, create it with `{"enabled": false}`. Restart your runner.
- **Find a missing dependency.** Check the first relevant `skipped` entry in the log. The [manifest guide](docs/MANIFESTS.md) explains version checks, provider order and conflicts. Restart after changes. A manifest in the plugins folder disables hot reload.

## Develop a mod

Follow the [SDK guide](docs/SDK.md) to build `Hello.asi`. It writes one line to the log on the first gameplay tick. The [C++ examples](sdk/examples/native) also include [MountReader](sdk/examples/native/MountReader.cpp) for verified file reads and [VisePulse](sdk/examples/native/VisePulse.cpp) for deferred events.

- The [plugin guide](docs/PLUGINS.md) covers native calls, entities, input and rendering. RC4 preserves the SHVI 1.18 C ABI.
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
