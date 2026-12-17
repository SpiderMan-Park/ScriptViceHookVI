# Offline checks with public VISE samples

The [optional test host](../tests/public_plugin.cpp) exercises three small programs from [letilav0/VISE](https://github.com/letilav0/VISE). It builds on the portable service in an existing ScriptHookVI DLL. It checks initialization, callback timing, pause, restart and unloading in a fresh process. This covers several ABI versions of the same samples. It cannot establish compatibility with other mods or a running game.

## Source and scope

The samples use the public VISE header, standard library, registration, counters and logging. Both SDK consumers unregister on shutdown. Hello has no shutdown export. The probe uses only reviewed, locally compiled examples. No VISE release binary, installer, external loader, game data or third-party sample source is bundled with this test.

The oldest Hello source goes with the ABI 1.0 headers. For ABI 1.1 through 1.5 the three source files are identical across builds, pinned to [v0.3.2](https://github.com/letilav0/VISE/tree/0f79f01ef49923bf59066a6fdee36971a5caaba3). Only the SDK headers change. This holds plugin behavior constant when testing the ABI boundary. The later C source in VISE's own tree includes additional Luau headers and is outside this test.

| Directory | Original source | Local file | SHA-256 |
| --- | --- | --- | --- |
| 10 | [plugins/hello-asi/src/main.cpp](https://github.com/letilav0/VISE/blob/f7675ff985cd0d076500904840a9c3badccd8c0c/plugins/hello-asi/src/main.cpp) | `hello.cpp` | `8917f45a2707b78a6b5886d50f9a9cf73db7c5a9eb605c345241b43901a90519` |
| 11 through 15 | [plugins/hello-asi/src/main.cpp](https://github.com/letilav0/VISE/blob/0f79f01ef49923bf59066a6fdee36971a5caaba3/plugins/hello-asi/src/main.cpp) | `hello.cpp` | `a1e9b32408e6c4a18e10c1f3144b236405c5f8e3ca70422244425d5b67563132` |
| 11 through 15 | [sdk/examples/consumer/plugin.c](https://github.com/letilav0/VISE/blob/0f79f01ef49923bf59066a6fdee36971a5caaba3/sdk/examples/consumer/plugin.c) | `client.c` | `4b0299503083f0038c93cd9c79db5d9ef4f596a2420b81c14dd0fb5357f34ae4` |
| 11 through 15 | [sdk/examples/consumer/plugin.cpp](https://github.com/letilav0/VISE/blob/0f79f01ef49923bf59066a6fdee36971a5caaba3/sdk/examples/consumer/plugin.cpp) | `consumer.cpp` | `4d422b69b0b58d36fe10c0a4466899005212200254f56aac4a170cb3bc174142` |

Use the exact source bytes, including LF line endings. These are the header revisions and SHA-256 digests. Retain the [VISE license](https://github.com/letilav0/VISE/blob/0f79f01ef49923bf59066a6fdee36971a5caaba3/LICENSE) with local copies.

| ABI | SDK revision | vise.h | vise.hpp |
| --- | --- | --- | --- |
| 1.0 | [f7675ff985](https://github.com/letilav0/VISE/tree/f7675ff985cd0d076500904840a9c3badccd8c0c/sdk/include) | [1b1f716badea56a06729c228bd5cee10293dd82e9b0d2df792b2093b937d3ea4](https://github.com/letilav0/VISE/blob/f7675ff985cd0d076500904840a9c3badccd8c0c/sdk/include/vise.h) | [4c578feb53a6b5d0fc2b70076be391d62cc3025280985880e62db2d29074b51b](https://github.com/letilav0/VISE/blob/f7675ff985cd0d076500904840a9c3badccd8c0c/sdk/include/vise.hpp) |
| 1.1 | [0f79f01ef4](https://github.com/letilav0/VISE/tree/0f79f01ef49923bf59066a6fdee36971a5caaba3/sdk/include) | [ddae6fc2de82ac8f3d3880a6113f5cebb8faa0dc97b3f29a1bc513f9797796c5](https://github.com/letilav0/VISE/blob/0f79f01ef49923bf59066a6fdee36971a5caaba3/sdk/include/vise.h) | [84a0cfb562b7e3dc6800f8db7547d4c2e9f7fdfcc27efb45c31735bea3077526](https://github.com/letilav0/VISE/blob/0f79f01ef49923bf59066a6fdee36971a5caaba3/sdk/include/vise.hpp) |
| 1.2 | [7e6c4b3e8e](https://github.com/letilav0/VISE/tree/7e6c4b3e8e045acbddc60c825ed367f7ad458b61/sdk/include) | [e4b75e0eab2b39710f00dda4ae4fd0e3c712742478057b1324af653d1f142b84](https://github.com/letilav0/VISE/blob/7e6c4b3e8e045acbddc60c825ed367f7ad458b61/sdk/include/vise.h) | [d9645e67b34654e5451ec9d3ffcec25ac4a524730b3223a3386d3aef3add0f5e](https://github.com/letilav0/VISE/blob/7e6c4b3e8e045acbddc60c825ed367f7ad458b61/sdk/include/vise.hpp) |
| 1.3 | [51e1cf744f](https://github.com/letilav0/VISE/tree/51e1cf744f1f2296bee363322b39c51072aa1eaa/sdk/include) | [c77d55d1e879934e260472f213694669711ea5b9d97ae9c0dfc0e5ca66b65b79](https://github.com/letilav0/VISE/blob/51e1cf744f1f2296bee363322b39c51072aa1eaa/sdk/include/vise.h) | [729de0d8a8ea8f03526ffdea00340e10bb58a4ad48fafe40a11eececf48abcc8](https://github.com/letilav0/VISE/blob/51e1cf744f1f2296bee363322b39c51072aa1eaa/sdk/include/vise.hpp) |
| 1.4 | [81d54fa212](https://github.com/letilav0/VISE/tree/81d54fa2124c6a0702635203dd20e403a04d4b17/sdk/include) | [7ee364732b0d679f39fca4c87c41d8d3cbcd364bd142dc462058fca424baa207](https://github.com/letilav0/VISE/blob/81d54fa2124c6a0702635203dd20e403a04d4b17/sdk/include/vise.h) | [3864c5044976c79c9735344ec3ee804e36e47579db9b11e446b059a7c6b12c5d](https://github.com/letilav0/VISE/blob/81d54fa2124c6a0702635203dd20e403a04d4b17/sdk/include/vise.hpp) |
| 1.5 | [a34396db34](https://github.com/letilav0/VISE/tree/a34396db342345cc8d6190c31d4b474bc0ccb46e/sdk/include) | [8669890f759dc2559b02cbb01e8a62228d955c7c85ab8d541126af6f586e1f20](https://github.com/letilav0/VISE/blob/a34396db342345cc8d6190c31d4b474bc0ccb46e/sdk/include/vise.h) | [fcd1687ca47dba4b7e3c4e43292055961d648b18a19250c9b2d876992908607e](https://github.com/letilav0/VISE/blob/a34396db342345cc8d6190c31d4b474bc0ccb46e/sdk/include/vise.hpp) |

## RC2 baseline

The reference DLL was `2.0.0-rc.2` with SHA-256 `eedc659671ba33b87404e2dc7cd2f8511d7e03aff87d045fec2f7431c2b4ae34`. Tests ran on Windows x64 with MSVC 19.50.35719. The only imported DLL reported by `dumpbin /dependents` in each sample build was `KERNEL32.dll`.

| VISE guest ABI | Sample builds | Observed RC2 result |
| --- | --- | --- |
| 1.0 | Hello | Accepted, one log per active tick |
| 1.1 and 1.2 | Three per ABI | Accepted, expected heartbeat and shutdown logs |
| 1.3, 1.4 and 1.5 | Three per ABI | Rejected during initialization, no plugin tick logs |

Each set ran twice. The seven accepted builds and nine rejected builds are sixteen sample and header combinations from three example projects. The newer headers require a larger host table and a higher minor version. Rejection is expected on a host below that minor. The examples do not test the newer event, fiber, keyboard, UI or native-call operations themselves.

## RC3 run

The same 16 builds ran twice on the RC3 runtime (SHA-256 `17793979d428b62b7b28b4c3d9e91c5902015a3237c243f95687d3ccebf76ec5`). The observer counted messages from the plugins themselves.

| VISE guest ABI | Builds | Observed per pass |
| --- | ---: | --- |
| 1.0 | 1 | Hello logged 600 times in 600 active ticks. |
| 1.1 through 1.4 | 12 | At each minor, Hello logged 4 heartbeats. Each consumer logged 599 ticks and confirmed unregistration. |
| 1.5 | 3 | The samples rejected initialization. No plugin tick callbacks ran. |

The 13 successes are header and sample combinations from three examples. The [guest extensions](VISE.md) have separate synthetic contract tests. The [32-file survey](SURVEY.md) remains a static inspection.

## Reproduce locally

Use a Windows x64 MSVC developer shell, an empty working directory outside the checkout and a known runtime build. Place the files above under subdirectories named `10` through `15`. Put the matching `vise.h` and `vise.hpp` in each directory. Verify the hashes with `Get-FileHash` and review all inputs before compiling. Untrusted ASIs execute with the process's privileges. The separate directory provides no security sandbox.

Build the driver from the checkout and compile only those source files. Adjust the two paths to your checkout and candidate DLL.

```powershell
$repo = (Resolve-Path '..\ScriptViceHookVI').Path
$dll = (Resolve-Path "$repo\build\release\ScriptHookVI.dll").Path
cl /nologo /W4 /EHsc /O2 /std:c++20 /utf-8 /MT /I"$repo\sdk\include" "$repo\tests\public_plugin.cpp" /link /OUT:public_plugin.exe /Brepro
if ($LASTEXITCODE) { throw 'Probe compilation failed' }

foreach ($abi in '10','11','12','13','14','15') {
    Push-Location -LiteralPath $abi
    try {
        cl /nologo /std:c++20 /utf-8 /W4 /EHsc /O2 /MT /LD /I. /Fohello.obj hello.cpp /link /OUT:hello.asi /Brepro
        if ($LASTEXITCODE) { throw 'Hello compilation failed' }
        if ($abi -ne '10') {
            cl /nologo /std:c11 /utf-8 /W4 /O2 /MT /LD /I. /Foclient-c.obj client.c /link /OUT:client-c.asi /Brepro
            if ($LASTEXITCODE) { throw 'C compilation failed' }
            cl /nologo /std:c++20 /utf-8 /W4 /EHsc /O2 /MT /LD /I. /Foclient-cpp.obj consumer.cpp /link /OUT:client-cpp.asi /Brepro
            if ($LASTEXITCODE) { throw 'C++ compilation failed' }
        }
    } finally {
        Pop-Location
    }
}
```

Set the expected maximum VISE guest minor to the one advertised by the candidate. RC2 uses 2. A host offering ABI 1.4 uses 4. The following commands run the positive cases and explicitly require rejection of newer samples.

```powershell
$maximumMinor = 4
foreach ($abi in '10','11','12','13','14','15') {
    $mode = if ($abi -eq '10') { 'legacy' }
            elseif ([int]$abi -gt 10 + $maximumMinor) { 'reject' }
            else { 'suite' }
    .\public_plugin.exe $dll $abi $mode
    if ($LASTEXITCODE) { throw "Unexpected result for $abi" }
}
```

Each invocation creates a new `probe-*` folder containing only the specified DLL, sample ASIs and generated `api=vise` manifests requiring `host.portable` and `script_tick`. Run outside a debugger. The host checks that its own thread can observe the expected `OutputDebugStringA` records before testing. It counts specific plugin messages within this process and lets Windows continue handling each debug record. A missing diagnostic channel fails the probe.

## Interpreting a positive run

- The registration records and loaded modules must match the requested set. The host supplies no game natives or presentation service.
- Each pass delivers 600 active ticks. The first 29 offline observations and a closed readiness gate deliver none. An unknown mode after tick 300 pauses delivery and resets the offline streak.
- The ABI 1.0 Hello logs every tick. The later Hello logs only on ticks 1, 2, 3 and 600. The consumers skip their first zero-delta tick. The probe waits for the clock to advance between ticks, producing 599 messages from each consumer. These are observed log counts.
- On the second pass a transition blocks further dispatch. Both consumers must confirm successful unregistration. All modules must be absent after each stop. The test checks for an idle session before finishing.
