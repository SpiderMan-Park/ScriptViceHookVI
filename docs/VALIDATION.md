# Validation and scope

## Offline verification

From an x64 MSVC shell with Ninja, CMake 3.24+ and Python 3.10+, run

```powershell
cmake --preset test
cmake --build --preset test
ctest --preset test
python tools/verify_package.py build/test/ScriptHookVI.dll
```

[CTest](../tests/CMakeLists.txt) builds the following checks locally. Test-only hosts and ASI fixtures stay inside the build tree.

| Coverage | Evidence |
| --- | --- |
| Core | Parsing, dispatch, fibers, callbacks, draw list concurrency, guards and catalog IDs |
| Public DLL | Required exports, C table layout, version reporting and inert-host behavior |
| Module lifetime | 100 cycles of reference acquisition, release and stale-address rejection |
| D3D12 | Ten WARP cases covering attachment, formats, faults, recovery and image resources |
| Integration | Synthetic Larp layout, gameplay fixture, mixed-ABI registration and concurrent shutdown |
| Distribution | Embedded source files, catalog digest, notices and license texts compared with the checkout |

WARP runs on Windows and needs an available graphics environment. A clean offline run does not exercise a real title.

## Rebuilding from the DLL

Windows resources 101 through 105 contain the notice, catalog, source ZIP, GPL text and CC BY text respectively. The verifier reads them as data without executing the DLL. For a DLL built from the checkout, `build/release/corresponding-source.zip` is the archive stored in resource 103.

Extract the verified source ZIP into an empty folder. From that folder, run

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target ScriptHookVI
```

The source package uses a fixed entry order and timestamp. Windows linker timestamps and toolchain differences may change the DLL digest. Use a full checkout to build the tests.

## In-game reference run

The [imported source](https://github.com/SpiderMan-Park/ScriptViceHookVI/tree/140f621c0e59601f1a8de1432858e0c0aad3ee4c) came from the tested `ScriptHookVI.dll`, file version `0.8.1.2`. The run used Larp 1.3.0, the Series S profile, title `1.0.2.1`, a copy of the save data and a temporary diagnostic ASI. VISE and DUET were present. No game files, diagnostic ASI or local logs are distributed.

| Observation | Reference result |
| --- | --- |
| Catalog binding | 6,827 bound, 2 denied, 0 mismatched IDs |
| Game-side callbacks | 361 ticks, with a successful timed wait |
| Entity queries | 16 samples with valid player references, coordinates and populated world pools |
| Presentation | 424 valid callbacks at 1920 × 1080 |
| HUD | The subtitle request returned `SHVI_OK` |
| Empty plugin directory | A separate startup reached the expected idle state |

The probe reported zero errors. The existing VISE module also produced a first-chance exception seen in the pre-installation log. The game continued running. This short smoke test did not validate every native, every mod or long-running stability.

The reference DLL's SHA-256 is `587f81a25737e43d8a477c2afa7d22e005253ee88738f5bffbd0a7d2862145c1`. Its source ZIP has SHA-256 `77e4a30c2b720c49ac9e2bb121aa173db9717820b51e7b6fa77dd42c5f704f04`. Its legacy direct and VISE version strings still reported `0.8.1.1`. The main branch corrects both using the project version. The reference counters apply only to that original DLL.
