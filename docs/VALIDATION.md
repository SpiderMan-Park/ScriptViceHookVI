# Validation and scope

## Standalone GameMount.4 offline tests

The Windows x64 candidate `2.0.0-rc.4.gamemount.4` has SHA-256 `ee0cc16d927d92f1c3679f4b6125f3d53386ac59d87248b0f5e005bd1fe3016d`. It was built without any editor source or external VISE runtime. The embedded source compiled in a separate, empty build tree. Both builds passed the source verifier for 151 embedded files. Their PE hashes differ.

* All 41 CTest cases passed, along with two Lua and two C# tests. The core suite passed ten consecutive runs after its input test was corrected to check current key state independently of earlier key presses. A nested symlink fixture was skipped because the account lacked Windows privilege 1314. Hard-link refusal was exercised separately.
* The plain ASI test paired the actual DLL with one test ASI containing only direct script imports. A mock callback clock drove two independent runs of 300 ticks. Each tick resumed the script once. Both runs unloaded cleanly without a JSON sidecar, editor or VISE runtime module.
* The portable test loaded the same DLL in a private folder and read every asset back by path. The 46 raw sample files totaled 27,844,968 bytes. All SHA-256 values matched. No editor data, recipes or title files accompanied the resources.
* The offline backend simulation observed 7 table redirects and 39 stream registrations. Adding a compatible mod, a conflicting table, a duplicate stream and a damaged mod resulted in 7 redirects and 40 registrations. Only the valid addition contributed a new file.
* A separate run shared one table across 300 synthetic mod folders with 300 unique stream names. Stream-only, table-only, empty, bad-build and all-invalid cases were also exercised.

GameMount.4 has no live title or F8 result. In particular, the prior title-aware editor acceptance below does not transfer to a raw folder. The [current loader](GAME_MOUNT.md) leaves title-specific validation to each mod.

## Private game mount acceptance on December 18, 2026

**Passed for the Michael kit in offline story mode.** The DUET test owner ran DUET 2.2.6 with LarpCity 1.3.1 (Windows x64, Series S configuration), Scarlett 1.0.2.1 and the prepared `michael_132e` title view. Two independent cold starts used the same `2.0.0-rc.4.gamemount.2` DLL. These results apply only to the private builds below. The public RC4 release has a separate offline record.

| Run | Candidate | Platform redirects | New stream registrations | SHVI and DUET alerts | GPU region read events | Exit |
| --- | --- | --- | --- | --- | --- | --- |
| `run01` | `gamemount.1` | 7/7 | 39/39 | 0 | 1 | 0 |
| `run02` | `gamemount.2` | 7/7 | 39/39 | 0 | 0 | 0 |
| `run03` | `gamemount.2` | 7/7 | 39/39 | 0 | 0 | 0 |

All three module reports showed SHVI and the DUET loader and core without an external VISE Core or VISE-VFS runtime module. The [integrated resource backend](GAME_MOUNT.md) includes MIT-licensed code from VISE. Each mounted name matched the receipt and all 46 staged file hashes matched. Every session reported `READY` with zero mount failures.

In each F8 sequence the player wore Jason's original 46 pieces, switched to Michael's 45, retained the same 45 on reopening the editor and returned to the original 46. All 12 player and preview comparisons had zero differences. The original and restored item IDs matched within each run. Both Michael snapshots per run matched the RC3 reference. Player freeze cleared on both closes in each run.

The test owner reported no first-chance exceptions or Larp rendering errors on either candidate 2 run. Candidate 1 logged one Larp GPU memory read error in `shadow.rs`, also observed with an earlier build. The cause remains undetermined. The native pause menu was not visually checked.

| DLL | SHA-256 |
| --- | --- |
| `gamemount.1` | `043f5db01c8ee03df77d8a1c03141496ebcc2c1ca504cfe7f25768ed41cc4d34` |
| `gamemount.2` | `1ddb46e32cad5eab1202285e875520de7bb6801699d69bb02eacfbbbae56a936` |

The test owner retained per-run runtime logs, module lists, mounted paths and outfit comparisons. Only the results are included here.

## 2.0.0-rc.4 offline verification

The Windows x64 build passed 38 CTest cases, two Lua tests and two C# tests. Windows denied permission to create a file symlink (error 1314), so that subcase was skipped. No game was launched. Live gameplay on [the four runners](RUNNERS.md) remains unverified. Scarlett 1.0.2.1 is still the only supported game build.

| Area | Observations |
| --- | --- |
| Runner detection | The player DLL was tested in 23 synthetic Windows process and directory layouts. Cases covered accepted paths, rejected process names and paths, safe mode and duplicate copies. |
| SessionProbe | A separate test DLL ran the compiled ASI with a simulated clock. All 41 checks passed for each of Larp, VODKA, Darner and VIctory, including script resumption, clock progress and completion of 120 active ticks. The package verifier rejected the test DLL. |
| DUET | The source-built 2.2.5 loader ran with a test core for 65 ticks in each positive case. F8 and character switching remain unverified. |
| Extracted packages | The player DLL passed 896 offline checks. All seven native examples built from the extracted SDK. The Lua and C# bridges ran together for 60,000 active ticks on each of two synthetic build keys and unloaded cleanly. |
| Endurance | The portable host completed 18 start/stop cycles in 90 seconds. Each plugin received 369,088 active ticks. The first, peak and final post-stop handle counts were all 138. |

The player ZIP contains only `ScriptHookVI.dll`, SHA-256 `5af853fee37e1f9645778ecc7f439990b1176bd149dea797f6b096f745eac051`. Rebuilding from its 137 embedded source files reproduced the source archive SHA-256 `560ebada4e1ab219d867ad457aebc94be1ccad10eb571a03778050c937a7ef3e`. Repackaging the same compiled inputs reproduced both ZIPs byte for byte.

## 2.0.0-rc.3 offline verification

The Windows x64 build passed 31 CTest cases with the optional DUET test enabled, plus two Lua tests and two C# tests. The suite includes the 18 pack-tool cases, 428 mount checks and 638 VISE guest assertions. One file symlink subcase was skipped because the account lacked Windows privilege 1314. The directory junction and hard link checks ran. Keyboard tests supplied synthetic events directly to the callback list. No game or full character editor was launched.

| Area | Observations |
| --- | --- |
| [VISE guest](VISE.md) | Cross-guest events, bounded queues, self-removal, fault isolation, script suspension and cancellation, focus changes and simulated modifier keys passed. A separate hidden-window D3D12 WARP fixture read back HUD pixels. |
| [Public examples](THIRD_PARTY_TESTS.md) | The same three examples built with several SDK revisions produced 13 accepted combinations through ABI 1.4. Three ABI 1.5 builds rejected the host. Two passes each. The separate [32-file survey](SURVEY.md) remains static. |
| [DUET](DUET.md) | A source-built loader, the original isolated host check and 26 named native ID checks passed against a synthetic profile. The loader drove a test core for 65 active ticks in each positive case. F8 and character switching remain unverified. |
| [Mount](MOUNT.md) | The compiler verified five external title targets. The DLL read 46 staged files (39 streams and seven platform files, 27,844,968 bytes). Every size and SHA-256 matched the reference files. A separate test used synthetic vehicle, map and character data. Game-side consumption remains unverified. |
| Title detection | The SDK identified Scarlett 1.0.2.1 from both a local Larp configuration and a direct title header. Ambiguous and unknown test images failed closed. Only this one game profile is supported. |
| Archive consumers | All six native examples built from the extracted SDK. MountReader and VisePulse loaded together on the extracted runtime. They completed 120 active ticks and unloaded on both the demo and the 46-file stage. Both prebuilt script bridges ran together for 60,000 active ticks on each of two synthetic build keys. |

The player archive contains one DLL, SHA-256 `17793979d428b62b7b28b4c3d9e91c5902015a3237c243f95687d3ccebf76ec5`. A clean build of its 136 embedded source files passed 896 offline DLL checks and reproduced the source archive SHA-256 `76402f82df0c1c0fc47bcf3c8cd8e5fa133dfbb197394e5a55a814e27bfa988d`. Repackaging the same compiled inputs reproduced both ZIPs byte for byte. Compiler output can vary between builds.

The final DLL ran in the portable host for 900 seconds across 180 start/stop cycles. Both plugins received 3,705,280 active ticks each. The VISE fixture verified a deferred event and fiber step per tick. Sessions alternated matching and mismatched mount builds. The first, highest and last post-stop handle counts were all 138. Private bytes were 7,430,144, 8,458,240 and 8,097,792 respectively. This exercise does not measure game frame rates or establish long-term in-game stability. To repeat it, run the service host command below with 900 seconds and the RC3 fixtures.

To reproduce the optional data comparison, use a private working folder and pass `tests/mount_roundtrip.py` the trusted test DLL. Pass `--stage` for the output of `sdk/tools/mount.py` and `--against` for the reference loose-file tree. Use `--samples` only for a trusted build of the included native examples. Without the options the test constructs synthetic data and loads no plugins.

## 2.0.0-rc.2 offline verification

The RC2 candidate passed 26 CTest cases plus four separate scripting tests. These include hidden-window WARP graphics cases, 247 planner checks and 17 pack-tool cases. The in-process fixture drives VISE tick and presentation registration, callback faults, inactive states and native availability on synthetic data. No RC2 game session was started.

- Four C++ examples and both bridges built from the extracted SDK. The supplied bridge binaries passed the individual lifecycle drivers. Both also loaded together on the extracted runtime, completed 60,000 host ticks on each of two synthetic builds, then unloaded. These fixtures have no game natives or graphics.
- A read-only check of an existing VISE installation matched 6,829 catalog IDs. Its three character records included one active kit. All 46 expected loose-file hashes and all five declared target-file hashes matched. No assets, local metadata, saves or game binaries are included. This does not validate F8, switching a character or applying assets in the game.
- The [package survey](SURVEY.md) is static. No third-party ASI was executed.
- Only one game profile is enabled. The build-specific plugin tests select providers for synthetic host keys. They do not add game profiles.

To reproduce the paired bridge test from an x64 MSVC prompt in the repository, point the second argument to the extracted SDK bridge directory. Only use the two bridges built from trusted source.

```powershell
cl /nologo /std:c++20 /EHsc /MT /I"sdk/include" tests/bridge_pair.cpp /Fe:build/test/bridge_pair.exe
build/test/bridge_pair.exe build/test/ScriptHookVI.dll path/to/extracted/sdk-package/bridges
build/test/tests/service_host.exe build/test/ScriptHookVI.dll build/test/tests/service_fixture.asi build/test/tests/guest_fixture.asi 600
```

The last command runs the portable host for ten minutes. The host samples private bytes and handle counts after stopping each session. The driver checks callback counts, delivery boundaries, data reads, release of both fixtures and idle session state.

The final RC2 DLL completed 120 portable sessions in 600 seconds. Both fixture plugins received 2,435,584 active ticks each. The first, highest and last post-stop handle counts were 127, 127 and 127. Private bytes were 7,614,464, 8,765,440 and 8,732,672 respectively. These measurements are from the synthetic host. They cannot establish game performance, a leak-free process or long-term stability. A file symlink subtest was skipped due to Windows privilege 1314. The junction checks ran.

The packaged DLL had SHA-256 `eedc659671ba33b87404e2dc7cd2f8511d7e03aff87d045fec2f7431c2b4ae34`. The embedded 130-file source archive rebuilt independently and retained SHA-256 `38f7ebdbc5ee87bbd876b91ba56f3bb627325a400edf3eba1054ddf5d19c8acb`. Repackaging the same compiled inputs reproduced both ZIPs byte for byte.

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

RC1 passed the 23 CTest cases included in that version. The optional file symlink check could not run without the Windows privilege. NTFS junction tests ran. The extracted SDK built four C++ examples and both script bridges. Both [bridge lifecycle tests](SCRIPTING.md) passed separately.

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
