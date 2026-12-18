# Optional services

The SHVI 1.18 table remains 392 bytes on Windows x64. Runtime 2.0 adds a separate query export. A plugin can keep using the original table on older runtimes when an optional service is absent. A required service should also appear in the plugin's [manifest](MANIFESTS.md).

## Query the running session

```cpp
#include <shvi/shvi.h>
#include <shvi/services.h>

bool canUseKeyboard() {
    const auto* runtime = static_cast<const shvi_runtime_v1*>(
        shvi_find_service(SHVI_RUNTIME_SERVICE, SHVI_RUNTIME_ABI_MAJOR));
    if (!runtime || runtime->abi_major != SHVI_RUNTIME_ABI_MAJOR ||
        runtime->size < sizeof(*runtime)) return false;
    shvi_session_v1 session{};
    return runtime->session(&session) == SHVI_OK &&
           session.state == SHVI_SESSION_ACTIVE && runtime->has("keyboard");
}
```

Call this from a gameplay tick. During plugin initialization the session can still be loading. Check capabilities there if you need to register callbacks early. Querying a table does not start a session. An unknown name or major returns null. The DLL owns its tables. Stop using them before unloading. Output records are caller-owned v1 copies with UTF-8 fields.

| Table | Purpose | Header |
| --- | --- | --- |
| `shvi.runtime` v1 | Session, capabilities, plugin diagnostics and claims | [services.h](../sdk/include/shvi/services.h) |
| `shvi.resources` v1 | Enumerate packs, resolve a key and read bytes at a given generation | [resources.h](../sdk/include/shvi/resources.h) |
| `shvi.host` v1 | Drive an explicit offline callback host | [host.h](../sdk/include/shvi/host.h) |
| `shvi.mount` v1 | Enumerate and read [verified loose files](MOUNT.md) by path | [mount.h](../sdk/include/shvi/mount.h) |
| `shvi.game_mount` v1 | Check [Larp platform redirects and stream registrations](GAME_MOUNT.md) | [game_mount.h](../sdk/include/shvi/game_mount.h) |

## Runtime diagnostics

- `session(&record)` copies the runtime version, host, profile, build, ticks, accepted and rejected plugin counts and native count. States are idle, loading, active, paused and blocked. A blocked session cannot resume gameplay callbacks.
- `plugin(index, &record)` enumerates the published results from index zero. Inspect the file, ID, version, result and reason. The host returns `SHVI_E_INVALID_ARG` for an out-of-range index and `SHVI_E_NOT_READY` outside a session. A snapshot can change between calls.
- `has("script_tick")` returns a Boolean. Use exact lowercase names. The common capabilities are `script_tick`, `diagnostics` and `claims`. Integrated sessions supply `host.integrated` and one of `host.larp`, `host.vodka`, `host.darner` or `host.victory`. Callback hosts advertise `host.vise` or `host.portable`. The `session.host` field contains the specific name without `host.`. Check `natives` and `resources` separately. Only integrated sessions offer `keyboard`, `entities` or `present` here. Availability cannot guarantee a particular native, a live entity, a rendered frame or a matching [pack](RESOURCES.md).

## Cooperating on input

To reserve F3, call `claim(SHVI_THIS_MODULE, "input.f3")` before binding it. On failure, leave that key alone or offer another binding. An owner can call `release(SHVI_THIS_MODULE, "input.f3")` early. Unregistering the module releases its claims. A claim only coordinates plugins that observe the same convention. Other code can still read the keyboard.

Use 1 to 95 characters from lowercase ASCII letters, digits, dots, underscores and hyphens. The runtime accepts up to 4,096 simultaneous claims. See [InputHud.cpp](../sdk/examples/native/InputHud.cpp).

## Host choices

**[Windows runners](RUNNERS.md)** use a compiled title profile. The runtime validates the build and catalog before activating the integrated game features. A host identifier or build number supplied by a plugin cannot change the detected profile.

**Cooperative host** is for a test application or a host you control. Load the DLL outside any automatic startup location and query `shvi.host`. Call all three functions on one dedicated thread outside the loader lock.

1. Call `start(nonzeroBuildKey)`. Only plugins explicitly requiring `"capabilities": ["host.portable"]` in their sidecar are eligible. The key selects compatible plugins and packs. This host provides no game discovery, native invocation or rendering.
2. Call `tick(mode, ready)` with the actual host state. Gameplay requires 30 consecutive offline observations and `ready == 1`. Unknown mode pauses callbacks and resets the streak. A transition or online report blocks the session for the remainder of the process. Treat `SHVI_E_NOT_READY` as a skipped tick.
3. Call `stop()` outside a callback before releasing the DLL. Do not start a second host in the same session.

**VISE as host** uses the explicit VISE 1.1 callback adapter. The external host provides ticks, enforces offline readiness and can forward supported native calls. Its reported build is a configured target.

**VISE as guest** requires a trusted ASI with `vise_plugin_init` and a sidecar selecting `"api": "vise"`. The [1.4 guest extension](VISE.md) adds optional event, script, HUD and key interfaces to the earlier metadata and menu-state queries. The bundled 1.1 prefix and the external host adapter are unchanged. Typed interface calls and game VFS remain unavailable. The runtime declines guest ownership when it detects an existing VISE core. Do not load the same plugin in two hosts.

### Guest capabilities and lifetime

- The guest checks `target_image` before requesting the matched image. An unrecognized, portable or blocked session cannot provide one. The `is_menu_open` query reports the SHVI input capture state. The runtime has no VISE menu of its own.
- With the `overlay` capability the guest may register up to 32 presentation callbacks during initialization. These run after the shared drawing pass on the presentation thread while gameplay is active. The tab label is advisory. There is no shared ImGui tab, draw context or native dispatch from these callbacks.
- Register callbacks during initialization. Event subscriptions can also change during the session. A busy callback can cause cross-thread removal to return `VISE_ERR_UNAVAILABLE`. Retain user data until successful removal or shutdown. A callback may unregister itself. Stale handles cannot remove a callback in a different slot or guest.
