# ScriptViceHookVI SDK 2.0.0-rc.4.gamemount.4

Build a Windows x64 ASI for offline story mode. The SDK targets SHVI C ABI 1.18. The separate `ScriptViceHookVI-Runtime.zip` contains the DLL that loads your plugin. You can build and inspect the examples without installing the runtime or the game.

## First plugin

Open an x64 MSVC developer shell with the Windows SDK, CMake 3.24 or later and Ninja. Run these commands in the extracted directory containing `sdk/` and `data/`.

```powershell
cmake -S sdk/examples/native -B build/native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/native
python -B sdk/tools/check.py inspect build/native
python -B sdk/tools/check.py native GET_GAME_TIMER
```

The checker needs Python 3.10 or later. A candidate has a plausible interface. The checker cannot establish that a plugin is safe or works in the game.

For a Visual Studio solution, use the following commands instead of the two Ninja commands. The ASIs will be in `build/vs/Release`.

```powershell
cmake -S sdk/examples/native -B build/vs -A x64
cmake --build build/vs --config Release
```

1. Install the separate runtime in `Larp/mods` while Larp is closed.
2. Copy just `Hello.asi` from the build directory into `Larp/mods/ScriptHookVI/plugins`.
3. Start Larp in offline story mode and enter the world. Look for `Hello from a story-mode plugin.` in `Larp/mods/ScriptHookVI/shvi.log`.
4. Start your own plugin from `sdk/examples/native/Hello.cpp`. Give it a unique file name. A sidecar is optional for a native plugin. Follow the load, tick and unload rules in `docs/PLUGINS.md`.

## Where to look

| Task | Files |
| --- | --- |
| Use the C function table | `sdk/include/shvi/shvi.h` and the CMake target `ScriptViceHookVI::sdk` |
| Use optional service tables and host capabilities | `docs/SERVICES.md`, `sdk/include/shvi/services.h` and `sdk/include/shvi/host.h` |
| Load loose resources on Larp and check game-side events | `docs/GAME_MOUNT.md` and `sdk/include/shvi/game_mount.h` |
| Require providers, choose an API or disable an ASI | `docs/MANIFESTS.md` |
| Choose a Windows runner, test the game clock and check script scheduling | `docs/RUNNERS.md` and `sdk/examples/native/SessionProbe.cpp` |
| Read a pack, display an F3 notification or count vehicles | `sdk/examples/native/README.md` and `docs/RESOURCES.md` |
| Build the optional Lua or C# bridges and test them offline | `docs/SCRIPTING.md` and `sdk/examples/{lua,csharp}` |
| Inspect a DUET installation, stage loose files and read them through the DLL | `docs/DUET.md`, `docs/PACKS.md` and `docs/MOUNT.md` |
| Build a VISE guest or check ABI coverage | `docs/VISE.md`, `docs/THIRD_PARTY_TESTS.md` and `sdk/examples/native/VisePulse.cpp` |
| Check a ZIP without extracting it | `docs/SURVEY.md` and `sdk/tools/survey.py` |
| Inspect ASIs or search the native catalog | `docs/CHECKER.md`, `sdk/tools/check.py` and `data/vi.json` |
| Link a supported direct import on Windows | `lib/x64/ScriptHookVI.lib` in the SDK archive. Table plugins do not require it. |

All integrated runners require Scarlett 1.0.2.1, build 1794606036. This build has offline runner coverage. Loose game assets currently target Larp only. A handler match alone cannot verify a signature. Preserve both halves of every 16-byte entity reference. A GTA V ASI cannot use this ABI unchanged.

SDK archives built with `--bridges` include optional bridges under `bridges/lua/` and `bridges/csharp/`. Archives built with `--probe` also include the prebuilt SessionProbe pair under `diagnostics/`. The other examples are source-only. Do not copy the SDK tree into the game. Only load trusted native code. See `LICENSE`, `NOTICE.txt`, `data/LICENSE` and the license files supplied with the VISE header and Lua sources.
