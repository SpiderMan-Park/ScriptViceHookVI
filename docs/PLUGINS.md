# Writing a Windows ASI plugin

The standard entry point receives a pointer to [`shvi_api`](../sdk/include/shvi/shvi.h). An ASI built this way only needs the public headers. It receives its function pointers when the host loads it.

For a ready-to-build project, see the [native examples](../sdk/examples/native/README.md). The [checker](CHECKER.md) inspects ASIs without running them. Describe dependencies in a [manifest](MANIFESTS.md) and query [optional services](SERVICES.md) at run time. The SDK also contains a [data pack reader](RESOURCES.md) and independent [Lua and C# bridges](SCRIPTING.md).

## Minimal plugin

Save the following as `hello.cpp`. It registers a tick callback and writes one message on the first gameplay tick. It changes no game state.

```cpp
#include <shvi/shvi.h>

namespace {
const shvi_api* host = nullptr;
bool reported = false;

void onTick(void*) {
    if (!reported) {
        reported = true;
        host->log("Hello from a story-mode plugin.");
    }
}
}

extern "C" SHVI_PLUGIN_EXPORT int shvi_plugin_load(const shvi_api* api) {
    if (!shvi_api_compatible(api)) return SHVI_E_ABI_MISMATCH;
    host = api;
    reported = false;
    return api->tick_register(SHVI_THIS_MODULE, onTick, nullptr);
}

extern "C" SHVI_PLUGIN_EXPORT void shvi_plugin_unload() {
    if (host) host->module_unregister(SHVI_THIS_MODULE);
    host = nullptr;
}
```

From the repository root in an x64 MSVC shell, run

```powershell
cl /nologo /std:c++20 /EHsc /MT /LD /I"sdk/include" hello.cpp /link /OUT:hello.asi
```

Copy only `hello.asi` into `Larp/mods/ScriptHookVI/plugins`. Restart Larp in offline story mode. The message appears in `shvi.log` after the game is ready. For CMake integration, add the `sdk` directory to your project and link your module against `ScriptViceHookVI::sdk`.

## Callback contract

| Context | Work allowed | Can call `script_wait` |
| --- | --- | --- |
| `shvi_plugin_load` | Check the ABI, register callbacks and initialize plugin state | No |
| Script fiber | Call natives and yield cooperatively | Yes |
| Tick callback or script point | Perform bounded game work and return promptly | No |
| Keyboard or presentation callback | Publish input or issue draw commands using the borrowed frame context | No |
| `shvi_plugin_unload` | Stop workers, release resources and unregister callbacks | No |

Make native calls only in a game-side script, tick or script-point callback. Never block the render thread waiting for the next tick. Hot reload can discard a suspended fiber without unwinding its stack. Keep resources that require shutdown in plugin-owned state.

## Compatibility and data lifetime

- Use `shvi_api_compatible` to require the complete table you compiled against. To target older tables, verify the major and check each required field with `SHVI_API_HAS` before access.
- Keep both halves of `shvi_entity_ref`. Recheck live entities on use. Entity pointers and script field pointers can become stale between frames.
- The runtime stores the native database as a build-specific catalog. Preserve its confidence labels. Verify availability and argument layout before a call. The direct name resolver rejects twelve ambiguous names shared by different SDKs.
- On this profile pickups share the object pool. A separate pickup-only enumeration is unavailable. Larp extensions for module fields and entity enumeration are declared in [larp.h](../sdk/include/shvi/larp.h).
- Build a Windows x64 ASI for this API. Renaming a GTA V plugin does not adapt its native IDs, parameter layout or entity references.
