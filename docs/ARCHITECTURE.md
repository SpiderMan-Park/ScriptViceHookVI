# Architecture

The runtime has two boundaries. A plugin consumes the public C table. The runtime reaches title-specific behavior through `GameProfile`. The Windows DLL owns the active session, so loading the library in an ordinary tool does not start a game session.

```mermaid
flowchart TD
    L[Larp mods folder] --> E[DLL entry and startup worker]
    E --> D{Plugins or hot reload?}
    D -->|No| I[Idle]
    D -->|Yes| V[Validate host and title]
    V --> P[GTA VI profile]
    P --> G[Readiness and offline guard]
    G --> S[Script scheduler and tick callbacks]
    A[ASI plugin] --> T[SHVI C function table]
    T --> S
    T --> N[Native invoker]
    N --> P
    T --> Q[Shared draw list]
    Q --> R[Direct3D 12 presentation]
```

## Ownership

| Boundary | Responsibility | Entry point |
| --- | --- | --- |
| Windows DLL | Host path, bootstrap, session ownership, plugin registration and teardown | [core_main.cpp](../src/core/core_main.cpp) |
| Core | Policy, script fibers, native dispatch, catalog, callback ownership and reload | [src/core](../src/core) |
| Game profile | Build checks, title readiness, native binding, entity references and HUD | [gta6_profile.cpp](../src/games/gta6/gta6_profile.cpp) |
| Engine | Draw commands, notifications and texture lifetime | [src/engine](../src/engine) |
| Rendering | DXGI presentation, back buffers, device state and overlay recovery | [overlay_d3d12.cpp](../src/core/overlay_d3d12.cpp) |
| Public interface | C ABI, optional C++ helpers and declarations for Larp extensions | [sdk/include/shvi](../sdk/include/shvi) |
| External dependencies | Dear ImGui, its DX12 backend, MinHook and the VISE header | [third_party](../third_party) |

## Startup and scheduling

1. `DllMain` checks the host and the DLL location. A worker handles title discovery outside the loader lock.
2. The worker chooses a single plugin folder. With no ASIs and no hot-reload flag it stops before installing callbacks. An unsupported profile or a missing required signature also leaves the runtime inactive.
3. The [title finder](../src/core/title_finder.cpp) temporarily holds a reference to each inspected module. After discovery the runtime checks the target architecture, timestamp and image size. The profile checks the native handlers against the embedded catalog.
4. The loader can call a plugin's registration entry point before the world is ready. The [offline guard](../src/core/online_guard.cpp) requires 30 consecutive offline observations and the readiness gate must be open before gameplay callbacks run. An unknown mode pauses them. A detected online session or transition stops them for the rest of the process.
5. Game-side work runs on the script callback path. Rendering consumes a published frame. A presentation callback borrows graphics objects only until it returns. Plugin authors must synchronize state shared between these paths.

## SDK ABI

`shvi_get_api(1)` returns the append-only C table. Check the table size before using an optional field. A new field belongs at the end. Any incompatible change needs a distinct ABI major. The SDK header version and the package version are independent of this contract.

[Direct imports](../src/core/exports.inc) and [registration](../src/core/registration.inc) share the active runtime with table plugins. The implementation fragments are included by `core_main.cpp` so they share a single session and do not introduce a second copy of the scheduler.

The [VISE callback adapter](../src/core/adapter.inc) requires an explicit host. Its reported build is a configured target. The host supplies ticks and controls session readiness. A successful adapter test cannot establish that a game image was found or that the Larp offline gate opened.

## Build graph

- `ScriptViceHookVI::sdk` is a header-only target for plugins.
- `runtime` is a static library shared by the DLL and offline test fixtures. Third-party dependencies have separate targets.
- `shvi_resources` packages only paths listed in [the manifest](../cmake/sources.txt). The archive carries everything required by the default release build, including the build scripts and license texts. Tests and documentation stay outside the DLL.
- `ScriptHookVI` links the runtime, entry points and Windows resources. The CMake project version supplies Windows metadata, the direct version string and the VISE descriptor.

When adding a runtime source file, update the manifest. Keep it sorted and unique. The build takes its runtime translation units from the `src/` entries, excluding the DLL entry point. Register new external dependencies explicitly in [third_party/CMakeLists.txt](../third_party/CMakeLists.txt). Run both the [package audit and regression suite](VALIDATION.md) before distributing a build.
