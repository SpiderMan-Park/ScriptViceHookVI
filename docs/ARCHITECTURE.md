# Architecture

The Windows DLL owns a single session. Plugins use the SHVI C table and can query optional services. Integrated title access goes through a compiled profile. A cooperative host can also drive offline callbacks without supplying a game image. Loading the library alone in an ordinary tool starts no session.

```mermaid
flowchart TD
    L[Windows runner mods folder] --> E[DLL entry and startup worker]
    E --> F{Safe mode?}
    F -->|Yes| I[Idle]
    F -->|No| D{ASIs, loose assets or hot reload?}
    D -->|No| I
    D -->|Yes| V[Validate host and title]
    V --> P[GTA VI profile]
    P --> B[Optional services]
    P --> H[Larp loose resources]
    B -->|Plain plugins| A
    B -->|Optional dependencies| M[Resolve plugin order]
    M --> A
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
| Plugin planner | Sidecars, compatibility, dependencies, exclusions and load order | [plugin_plan.cpp](../src/core/plugin_plan.cpp) |
| Services | Session and plugin snapshots, capabilities and name claims | [services.inc](../src/core/services.inc) |
| Resource service | Read-only pack catalog, provider selection and bounded reads | [resource_service.cpp](../src/core/resource_service.cpp) |
| Loose files | Check supported data trees and serve verified ranges by virtual path | [asset_folders.inc](../src/core/asset_folders.inc) and [mount_service.cpp](../src/core/mount_service.cpp) |
| Game resource loading | Route supported platform files and register new streams on Larp | [game_mount.cpp](../src/core/game_mount.cpp) |
| Game profile | Build checks, title readiness, native binding, entity references and HUD | [gta6_profile.cpp](../src/games/gta6/gta6_profile.cpp) |
| Engine | Draw commands, notifications and texture lifetime | [src/engine](../src/engine) |
| Rendering | DXGI presentation, back buffers, device state and overlay recovery | [overlay_d3d12.cpp](../src/core/overlay_d3d12.cpp) |
| Public interface | C ABI, optional C++ helpers and declarations for Larp extensions | [sdk/include/shvi](../sdk/include/shvi) |
| External dependencies | Dear ImGui, its DX12 backend, MinHook and MIT-licensed VISE headers and resource components | [third_party](../third_party) |

## Startup and scheduling

1. `DllMain` checks [runner identity and placement](../src/core/runner_layout.h). The first eligible copy claims a process-specific marker before creating the worker. Subsequent automatic copies remain inactive. A worker handles title discovery outside the loader lock. See the [runner guide](RUNNERS.md) for supported paths and test scope.
2. The worker chooses a single plugin folder. A primary `safe_mode.on` flag takes precedence over legacy plugins and stops startup before game callbacks. With no ASIs, loose resources or hot-reload flag it stops before installing callbacks. An unsupported profile or a missing required signature also leaves the runtime inactive.
3. The [title finder](../src/core/title_finder.cpp) temporarily holds a reference to each inspected module. After discovery the [profile registry](../src/core/profiles.h) requires one matching target architecture, timestamp and image size. The profile checks the native handlers against the embedded catalog. Only Scarlett 1.0.2.1 is registered.
4. On Larp, the [loose mod loader](GAME_MOUNT.md) checks supported asset folders independently of ASIs. The host exposes optional [data services](SERVICES.md) and loads plain native ASIs directly. For plugins with [optional metadata](MANIFESTS.md), providers must initialize successfully before their dependents. A sidecar disables hot reload for that session.
5. The loader can call a plugin's registration entry point before the world is ready. The [offline guard](../src/core/online_guard.cpp) requires 30 consecutive offline observations and the readiness gate must be open before gameplay callbacks run. An unknown mode pauses them. A detected online session or transition stops them for the rest of the process.
6. Game-side work runs on the script callback path. Rendering consumes a published frame. A presentation callback borrows graphics objects only until it returns. Plugin authors must synchronize state shared between these paths.

## SDK ABI

`shvi_get_api(1)` returns the append-only C table. Check the table size before using an optional field. A new field belongs at the end. Any incompatible change needs a distinct ABI major. The SDK header version and the package version are independent of this contract.

[Direct imports](../src/core/exports.inc) and [registration](../src/core/registration.inc) share the active runtime with table plugins. The implementation fragments are included by `core_main.cpp` so they share a single session and do not introduce a second copy of the scheduler.

The [VISE callback adapter](../src/core/adapter.inc) requires an explicit host. Its reported build is a configured target. The host supplies ticks and controls session readiness. A successful adapter test cannot establish that a game image was found or that the Larp offline gate opened.

The [VISE guest adapter](../src/core/vise_guest.inc) handles the opposite direction. It requires a manifest opt-in and declines a detected VISE core. The [1.4 guest subset](VISE.md) adds a session-scoped event queue, scheduler-backed scripts and conditional input and HUD callbacks. HUD commands run inside the shared draw pass. Presentation callbacks run after that pass. No VISE menu or shared ImGui tab is provided. The [cooperative host](../src/core/portable.inc) accepts only explicitly portable plugins, keeps its own offline gate and has no game bindings. See [services](SERVICES.md) for host responsibilities and feature checks.

## Build graph

- `ScriptViceHookVI::sdk` is a header-only target for plugins.
- `runtime` is a static library shared by the DLL and offline test fixtures. Third-party dependencies have separate targets.
- `shvi_resources` packages only paths listed in [the manifest](../cmake/sources.txt). The archive carries everything required by the default release build, including the build scripts and license texts. Tests and documentation stay outside the DLL.
- `ScriptHookVI` links the runtime, entry points and Windows resources. The CMake project version supplies Windows metadata, the direct version string and the VISE descriptor.

The [packager](../tools/package_release.py) verifies the DLL and creates a one-file runtime ZIP plus an SDK ZIP from [listed SDK inputs](../tools/sdk_files.txt), guides, license files, the catalog and the import library. The optional `--bridges` flag includes six ready-to-copy bridge files in the developer archive. Keep example builds outside the source tree. The Lua dependency belongs only to the separate bridge example.

When adding a runtime source file, update the manifest. Keep it sorted and unique. The build takes its runtime translation units from the `src/` entries, excluding the DLL entry point. Register new external dependencies explicitly in [third_party/CMakeLists.txt](../third_party/CMakeLists.txt). Run both the [package audit and regression suite](VALIDATION.md) before distributing a build.
