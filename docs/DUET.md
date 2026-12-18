# DUET compatibility

This guide describes an optional editor and its older integration. The independent runtime has no editor dependency. For [loose resources](GAME_MOUNT.md), the editor must check its own title data and package integrity. The runtime reports an empty title ID and zero external title checks. A successful preflight does not confirm that a specific editor version supports this mode.

## Installation preflight

Use the [offline checker](../sdk/tools/duet.py) to check an existing installation before troubleshooting an editor that will not start. Run it in the extracted SDK directory with Python 3.10 or later. Pass the local Larp root containing `bin`. No game session, elevated prompt or network access is needed.

```powershell
python -B sdk/tools/duet.py "C:\Games\Larp"
python -B sdk/tools/duet.py "C:\Games\Larp" --json
```

The tool reads directory entries, configuration files, manifests and PE structures. It does not execute plugins, start Larp, edit configuration, install characters, rebuild a mount or select a title. It checks the expected files on disk even if a host is currently stopped. Run it on a stable installation.

## Interpret a report

| Status | Exit code | Meaning |
| --- | --- | --- |
| `candidate` | 0 | No issue found in the standard layout and metadata examined. |
| `review` | 0 | At least one warning, such as an inactive copy or an experimental guest route. Review the issues before proceeding. |
| `blocked` | 1 | An expected component is missing, a conflict is possible, or a check failed. Unsupported custom layouts also need manual review. |
| Argument error | 2 | Supply a local Larp root without parent traversal. |

The JSON report includes `routes`, `hosts`, `binaries`, `issues` and any available `catalog` and `libraries` records. Each issue gives a severity, a stable code, a relative path and a message. A basic layout failure can end the check early. Every report has `static_only: true` and `runtime_verified: false`.

## Check the owner

Use one DUET loader. The standard VISE route places `vise_core.dll` under `bin`, `duet.asi` under `bin/plugins` and `duet_core.dll` under `bin/plugins/duet_core`. Separate SHVI and VISE hosts may be present on disk at the same time. Their presence alone does not establish which plugins are running. Compare the reported plugin directories before making changes.

- `duplicate_editor`, `renamed_copy` and `editor_conflict` flag extra DUET candidates, byte-identical renamed loaders and other known appearance editors. The scan considers the immediate plugin directories. A conflicting editor file can matter even before it loads.
- `guest_ownership` flags a proposed SHVI guest when a separate VISE core is installed. In-game guest selection also depends on which modules have already loaded. The SHVI guest adapter declines a detected VISE core.
- `inactive_copy` identifies a DUET copy under a disabled manifest, an inactive plugin directory or SHVI safe mode. SHVI safe mode does not disable a separate VISE host.
- `guest_opt_in` and `wrong_host` indicate an incompatible [guest manifest](MANIFESTS.md). An experimental SHVI guest needs an explicit `"api": "vise"` and the integrated Larp path. The portable test host has no native backend. A legacy SHVI DLL without the optional service query is flagged. A service export alone cannot establish guest support.

DUET needs VISE 1.1 tick registration, unregistration, the script tick capability and native calls. Its loader initializes a separate core. The checker verifies named x64 entries for the loader and the core, including `core_host_check`, `core_init`, `core_tick` and `core_shutdown`. This cannot verify callback signatures, host capability reports, successful core initialization, input handling, or whether F8 opens the editor.

## Verify the data path

The default VISE profile and native map under `bin/profiles` must identify Scarlett 1.0.2.1. The tool compares the numeric ID sets in that map and the SDK catalog and reports denied IDs separately. Shared IDs can still have different names or argument layouts. No native is invoked or authenticated.

For a DUET library, the tool checks schema 1 character IDs, the `active.tsv` mount identity and the declared files of active kits. It also checks for nonempty mounted stream and platform files, conflicting declared digests, title selection and VISE-VFS configuration where applicable. The counts measure unique indexed files found on disk. The tool does not recompute content hashes, authenticate index fingerprints, inspect game archives or validate a title overlay's contents. A copied installation may carry a stale mount identity.

A title-backed kit needs a matching `title.id` and a prepared `DUET-data/View` selected before launch. VISE-VFS is a separate component. The SHVI [read-only pack service](RESOURCES.md) cannot supply VISE-VFS or replace a prepared title view. Treat an experimental guest with active kits as blocked. Never point two loaders at one live mount.

## Limits

The checker supports the default directories. It rejects symbolic links and reparse points along inspected paths, limits each scanned directory to 4,096 entries, and bounds PE and manifest reads. It does not recursively scan backups, inspect running processes or follow custom paths from configuration. A modified plugin can still be unsafe. Actual compatibility requires a separate offline game test with the exact runtime, editor, selected title and installed characters.

## Optional loader integration test

From a full source checkout, an x64 MSVC shell can build the real DUET loader against a locally supplied VISE SDK. This test is separate from the static checker. It executes code built from the external loader sources. Review those sources and headers before enabling it. Use a short, local build path. Both external paths are empty by default.

```powershell
cmake -S . -B build/duet -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DSHVI_DUET_SOURCE=C:/src/DUET/source -DSHVI_DUET_VISE_INCLUDE=C:/src/VISE-0.3.2/sdk/include
cmake --build build/duet --target duet_loader_test
ctest --test-dir build/duet -R '^duet_loader$' -V
```

The test builds only DUET's `src/loader.cpp` and its catalog headers. It reads the version from the external CMake file without running the DUET build scripts. All test files stay under the build tree. The test executable links the production loader, guest adapter and native dispatch code, using an in-process offline profile with one synthetic timer. The only core DLL supplied to DUET is a test stub. Neither the loader nor the stub ships in the runtime or SDK.

For the reviewed DUET 2.2.3 source, append `-DSHVI_DUET_CHECK_CORE=ON` when configuring. This also compiles the original `core_host_check` function in isolation, after verifying its normalized source digest. It checks the host table against both native-capable and unavailable cases. The test reads the 26 named constants in the `nat` namespace of `src/engine/game_api.inc` and verifies that the embedded catalog can resolve their IDs. These checks exclude inline call sites, parameter layouts, binary offsets, actual handlers and editor startup.

The reference run used DUET 2.2.3 and VISE 0.3.2 headers (ABI 1.1). It verified the following cases.

- Without native support, the loader refused to start before publishing a mount or calling the core.
- The separately compiled original host check returned `VISE_ERR_NOT_SUPPORTED` without native support and `VISE_OK` with the synthetic timer available. All 26 declared IDs were recognized.
- With one synthetic NPC and one synthetic kit, DUET published its own mount index and two small text payloads. The test checked their bytes. The stub received one host check, one initialization, 65 ticks, 65 successful simulated timer calls and one shutdown. Readiness paused the callbacks and a simulated transition blocked them.
- A second session introduced a competing editor filename after startup. DUET stopped its stub once and left the competing file untouched. The test never loaded that file.

This verifies the loader protocol in an isolated host. The full editor core, F8 interaction, character changes, game assets, VISE-VFS and in-game rendering remain outside this test. The [mount service](MOUNT.md) has separate byte-level tests.
