# Validation and scope

## 2.0.0-rc.1 on Larp

The release DLL was tested on December 17, 2026 in a separate Larp 1.3.0 installation with the Series S profile, Scarlett 1.0.2.1 (build `1794606036`) and a copy of the save. Only offline story mode was used. This installation had no VISE core or DUET. No game data, save files or machine logs are distributed.

| Observation | Result |
| --- | --- |
| Catalog binding | 6,829 entries, 6,827 bound, 2 denied, 0 ID mismatches |
| Plugin registration | Six successful loads, including a diagnostic ASI built against the earlier SDK |
| Dependency and pack | PackReader read the demo key. Hello depended on PackReader in this run and loaded after it. One active pack, zero conflicts. |
| Game callbacks | Hello printed its first message. EntityCount read the vehicle pool. The Lua and C# bridges each logged ticks 1 and 600. |
| Read-only probe | 245 ticks in 15.125 seconds, 12 valid player and coordinate samples, zero probe errors |
| World pools | All three pools were populated in 9 of 12 samples. The first three vehicle counts were zero. |
| Presentation | The probe validated 308 callbacks at 1920 x 1080. |
| Wait and HUD | An 80 ms wait resumed after 125 ms. The subtitle call returned `SHVI_OK`. |

The probe stopped counting before the longer bridge run ended. The host produced device and graphics warnings and recreated its window after a close request. The isolated process was then stopped manually. A clean game exit, performance impact, long sessions, F3 input, live VISE/DUET integration, other titles and other game builds remain unverified. A bound ID cannot establish that its full signature or behavior is correct.

The release DLL has SHA-256 `59c83075b90b5d64773b91a82bb237ce383f5b2f6b336733d3f092f67a6384ab`. Its embedded source ZIP has SHA-256 `7732e5bf997059e50e5c406f603571c964c5bf5a90473c20a5f0b313ae94bbb9`.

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
| Player startup | Safe mode in a simulated Larp directory, manifest eligibility, dependency order, cycles and conflicts |
| Host services | Two synthetic host build keys, a VISE guest fixture, capability queries, claim contention, thread checks and the offline gate |
| Data packs | 512-provider fixture, path and junction checks, read limits, replacement and shutdown |
| SDK | Static inspection of real ASI fixtures plus invalid input and catalog queries |
| Distribution | Embedded source files, catalog digest, notices and license texts compared with the checkout |

All 23 CTest cases passed for this candidate. The optional file symlink check could not run without the Windows privilege. NTFS junction tests ran. The extracted SDK built four C++ examples and both script bridges. Both [bridge lifecycle tests](SCRIPTING.md) passed separately.

WARP runs on Windows and needs an available graphics environment. A clean offline run does not exercise a real title.

## Rebuilding from the DLL

Windows resources 101 through 105 contain the notice, catalog, source ZIP, GPL text and CC BY text respectively. The verifier reads them as data without executing the DLL. For a DLL built from the checkout, `build/release/corresponding-source.zip` is the archive stored in resource 103.

Extract the verified source ZIP into an empty folder. From that folder, run

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target ScriptHookVI
```

The source package uses a fixed entry order and timestamp. Windows linker timestamps and toolchain differences may change the DLL digest. Use a full checkout to build the tests.

## Historical reference run for 0.8.1.2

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
