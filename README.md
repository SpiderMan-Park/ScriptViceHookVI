# ScriptViceHookVI

**English** · [Simplified Chinese](README.zh-CN.md)

ScriptViceHookVI loads `.asi` mods for **GTA VI offline story mode** on Windows x64. Install your mods separately. The runtime has no built-in trainer or menu.

## RC4 source preview

The main branch targets **2.0.0-rc.4**. The downloads below still contain RC3 for Larp.

- RC4 recognizes [native mod directories](docs/RUNNERS.md) for Larp, VODKA, Darner and VIctory. The first eligible RC4 copy owns automatic startup. Plugins can [select a runner](docs/MANIFESTS.md#build-and-runner-variants) while retaining the SHVI 1.18 ABI.
- The log records the first and 120th completed gameplay ticks. The optional [SessionProbe](sdk/examples/native/README.md#check-an-offline-session) checks script resumption and clock progress. The [SDK checker](docs/CHECKER.md#check-a-runner) accepts `--runner`.
- [RC4 tests](docs/VALIDATION.md) use isolated Windows fixtures and a simulated game profile. Live gameplay on all four runners remains unverified. Only Scarlett 1.0.2.1 is recognized.

## Download RC3

| For | Download | Contents |
| --- | --- | --- |
| **Players** | [ScriptViceHookVI-Runtime.zip](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/download/v2.0.0-rc.3/ScriptViceHookVI-Runtime.zip) | Just `ScriptHookVI.dll`. Start here to install mods. |
| **Mod authors** | [ScriptViceHookVI-SDK.zip](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/download/v2.0.0-rc.3/ScriptViceHookVI-SDK.zip) | SHVI 1.18 headers, x64 import library, NativeDB, six C++ examples, prebuilt Lua and C# bridges, and offline tools. |

[2.0.0-rc.3 prerelease notes and SHA-256 checksums](https://github.com/SpiderMan-Park/ScriptViceHookVI/releases/tag/v2.0.0-rc.3) · [Installation](#install-or-upgrade) · [Test results](docs/VALIDATION.md)

**Compatibility** · Scarlett 1.0.2.1 (build `1794606036`) is the only supported game build. GTA V ASIs are incompatible. Only install trusted plugins because each ASI runs native code inside Larp.

## RC3 highlights

- **Plugin selection.** The loader uses [manifests](docs/MANIFESTS.md) to select a plugin variant for the current build, check dependencies and log conflicts. The [SDK checker](docs/CHECKER.md) can detect the build from your Larp configuration (`--larp`) or the game executable (`--title`) without launching the game.
- **Lua and C# scripts.** Each [optional bridge](docs/SCRIPTING.md) runs up to 16 scripts with delayed callbacks, entity counts and on-screen notifications. If a script fails at startup or during a tick, the bridge disables that script and logs its name.
- **VISE plugins.** The [VISE 1.4 guest subset](docs/VISE.md) supports cross-plugin events, cooperative scripts, HUD drawing and key callbacks. Enable a compatible guest with `"api": "vise"` in its manifest. Use only one host per plugin.
- **Resource packs.** The [pack tools](docs/PACKS.md) check dependencies, conflicts and SHA-256 hashes. Plugins can read staged character, vehicle and map files through [`shvi.mount`](docs/MOUNT.md). The game still needs a separate loader such as VISE-VFS to see those files.
- **DUET.** The [DUET checker](docs/DUET.md) flags missing files, duplicate loaders and character pack conflicts. The loader and host check passed in isolation. Opening the editor with F8 and switching characters in game remain unverified.

**Offline testing** · RC3 passed 31 tests plus four scripting tests. The portable host completed 180 start/stop cycles in 15 minutes. [Three public VISE examples](docs/THIRD_PARTY_TESTS.md) passed in 13 combinations of sample and SDK version across ABI 1.0–1.4. RC3 has not been tested in a live game session.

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

With no plugins the runtime stays idle by default. If only the legacy `mods/shvi/plugins` directory contains ASIs, the runtime uses that directory and writes `mods/shvi/shvi.log`. It selects one directory per run.

For a mod that requires a script bridge, follow the [bridge installation guide](docs/SCRIPTING.md#install). Copy only the required files from the SDK. The C# bridge requires the Windows x64 .NET 10 runtime.

## If a mod prevents startup

- **Skip all plugins.** Close Larp and create an empty file named `safe_mode.on` inside `Larp/mods/ScriptHookVI`. Check that Windows did not append `.txt`. On restart, ScriptViceHookVI skips its plugins and game hooks. Rename the file to `safe_mode.off` to resume on the following start.
- **Disable one plugin.** For `Compass.asi`, set `"enabled": false` in the adjacent `Compass.shvi.json`, keeping the other settings. If the file does not exist, create it with `{"enabled": false}`. Restart Larp.
- **Find a missing dependency.** Check the first relevant `skipped` entry in the log. The [manifest guide](docs/MANIFESTS.md) explains version checks, provider order and conflicts. Restart after changes. A manifest in the plugins folder disables hot reload.

## Develop a mod

Follow the [SDK guide](docs/SDK.md) to build `Hello.asi`. It writes one line to the log on the first gameplay tick. The [C++ examples](sdk/examples/native) also include [MountReader](sdk/examples/native/MountReader.cpp) for verified file reads and [VisePulse](sdk/examples/native/VisePulse.cpp) for deferred events.

- The [plugin guide](docs/PLUGINS.md) covers native calls, entities, input and rendering. RC3 preserves the SHVI 1.18 C ABI.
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
