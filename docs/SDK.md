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

## RC5 optional game calls

[English](docs/RC5.md) · [Simplified Chinese](docs/RC5.zh-CN.md). The headers in `sdk/include/shvi/story.h` list the names and slot contracts. Always use runtime discovery, even when building with the latest headers.

## RC6 toolkit

Include `shvi/services.h` and `shvi/toolkit.h`. Resolve the optional service from a loaded plugin. The original 1.18 table does not grow. Never keep a pointer beyond runtime unload.

```cpp
auto* t = static_cast<const shvi_toolkit_v1*>(shvi_find_service(SHVI_TOOLKIT_SERVICE, 1));
if (t && t->size >= sizeof(*t) && t->abi_major == 1 && t->block_key) {
    t->block_key(VK_RETURN);
}
```

- Request individual virtual keys on every game callback that needs them. Input expires on the next publish or after 500 ms. `block_key` returns SHVI_OK or a negative status. No whole-keyboard fallback is implicit.
- `version` packs the numeric core version. Use `version_text` to identify the release candidate. Version, host and profile text calls return bytes written excluding NUL, or zero. Call `feature` in a script callback with one of the 17 names below. Availability is a preflight. Unknown names return -1.
- `enumerate` uses SHVI_ENTITY_* and returns the total or a negative status. Clamp the total to the supplied capacity before iterating. Entity references are 16 bytes.
- `vehicle_create`, `object_create` and `give_weapon` need an active offline script fiber on build 1794606036. Stream the model first, keep it requested until the operation completes and pass finite world coordinates. These calls yield. Do not hold a lock or an open script context across a call. A 1 result means two successive observations of one newly seen matching entity near the request or a confirmed carried weapon. Zero means no confirmed result. Never automatically repeat it. The shared task slot retains a late task until completion and unpin, even after timeout or unloading the caller. A failed pin suspends this channel until the session ends.
- Plate text uses 1 to 8 uppercase ASCII letters, digits and internal spaces. Supply 9 bytes to read. The plate and grant functions return 1 or 0. Check the current game profile. Regular HUD methods use SHVI statuses. A tagged subtitle returns a nonzero ID. A stale ID cannot clear a newer tagged subtitle. Avoid mixing tagged and untagged writes.
- The public export names for this service are getHookVersion, getHookBuild, getGameBuildName, getLayerName, getHookFeature, blockGameKey, worldGetAll, spawnVehicle, spawnObject, giveWeapon, vehiclePlateGet, vehiclePlateSet, hudSubtitle, hudSubtitleClear, eventSubscribe, eventUnsubscribe and eventEmit. Use the service table for typed calls. The legacy blockGameKey export returns void.
- Keep using the SHVI wallet, bank, stash and total constants in story.h. Account numbering and command semantics are host-specific.

### Local plugin messages

Use subscribe(SHVI_THIS_MODULE, "my_mod.changed", callback, context) to receive a positive subscription ID, or 0 on failure. A wildcard topic "*" receives all messages. Emit accepts ASCII letters, digits, hyphens, underscores, dots and colons in topics of 1 to 95 bytes. UTF-8 bodies of up to 32 KiB are copied. A return of 1 means accepted, with no delivery guarantee. There are at most 128 subscriptions and 64 queued messages. Up to eight messages are delivered per active tick. Messages emitted inside a handler wait for another tick. Unsubscribe and module unregister suppress future callbacks. The plugin owns its context and must let any in-flight callback finish. Handlers run on the game thread without yielding. Subscribers only receive notifications that plugins explicitly emit. No game state is polled for this service.

## RC7 services

RC7 services remain unchanged in RC8.

Use shvi_find_service with major 1. Check size and abi_major before calling any function. All four services are optional. Script callbacks can issue requests while the offline session is active. No additional loader is used.

- [shvi.menu](../sdk/include/shvi/menu.h) copies UTF-8 pages, up to 128 pages and 256 items per page. Enumerate through list and page_info. item_info returns kind, or -1. A host can render these rows with its own UI. A choice uses LF-separated options. Set changes the value silently. Use queues an action, toggle, choice or slider callback and updates state only when accepted. Links stay within their owner. Callback delivery is limited to 16 per tick, queue capacity 128. Never yield from the callback. Module unregister drops pages and pending work. Do not free the context during an active callback.
- [shvi.controls](../sdk/include/shvi/controls.h) includes foreground keyboard text, client mouse position and wheel, XInput, inventory reads, bounded grants and balance helpers. Wheel requires window event registration. Only the first connected XInput controller is read. A grant requires a script fiber and can time out after submission. Do not retry blindly. Balance writes are requests. Read the same account on another tick to verify. See story.h for the three writable account limits.
- [shvi.canvas](../sdk/include/shvi/canvas.h) supports lines, simple polygons, clipping, regular, bold and display text, static image regions and dynamic BGRA textures. Texture pixels are copied, limited to 16 MiB per upload and 64 MiB of registered pixel data. Image dimensions are known after decode. Frame publication is per script tick. Unclosed clipping ends at the callback boundary. The existing present backend runs on D3D12. No additional renderer or system fonts are installed.
- [shvi.sound](../sdk/include/shvi/sound.h) plays local PCM WAV files below the plugin directory, 16-bit mono or stereo at 8 to 96 kHz, at most 4 MiB per file. Up to 16 voices. Handles are owner-scoped. Loading and playback are opt-in. Volume is per voice. No test plays sound automatically.

Service names and C exports describe this SDK only. Other loaders' plugin binaries require a separate ABI and lifecycle review. This release does not add arbitrary memory access, online hooks, download or save interception services.

## RC8 optional story calls

Build 1794606036 only. Call native_exists for each name before use. The public ABI remains 1.18. The runtime does not load an editor or a trainer to supply these calls.

| Call | Arguments | Result |
| --- | --- | --- |
| VI_FAST_OPENING | signed -1 to read, 0 or 1 to write | 0 or 1, negative on failure. Controls the new-game opening only |
| VI_WALLET_LIMIT | same | 0 for 20,000 or 1 for 99,999,999, negative when unknown |
| VI_SNOW_LEVEL | signed -2 to read, -1 for natural, 0 through 1000 to set | current level or -2 on failure. Cars and vegetation only |
| VI_INVENTORY_SLOT_FITS | item, slot, low and high parent GUID halves | capacity, -1 for no match, -2 on failure |
| VI_INVENTORY_ADD_AT | same | 0 submitted, nonzero otherwise. Re-read the same child before equipping and never retry an ambiguous result |

Run on a permitted story callback. Inventory requests are scoped to the active story character. Two GUID halves are scalar slots. No raw addresses are part of the API. Recheck character, parent and slot on later frames. Changes to inventory and balances may persist. Save the previous value before applying any override and release only settings you still own.
