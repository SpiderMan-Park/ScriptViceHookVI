# Optional Lua and C# bridges

These Windows x64 examples build independent ASI plugins against the public
[`shvi_api`](../sdk/include/shvi/shvi.h) table. The host DLL does not require
Lua, .NET or either plugin. Each example owns one script and passes it the
number of unblocked ticks since load and the build number from `game_build()`.
A script can return one UTF-8 log message per tick, up to 1,024 bytes with no
embedded NUL. The samples do not expose game pointers or native calls.

## Build and run the offline checks

Use an x64 MSVC developer prompt with CMake 3.24 or later and Ninja. Start
in the SDK directory containing `include/` and `examples/`. The two builds
are independent. For C# only, put the Windows x64 .NET 10 SDK on PATH,
including its reference and native hosting packs. All necessary Lua sources
are included. The C# build supplies a local empty package feed to the SDK.

```powershell
cmake -S examples/lua -B build/lua -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/lua
ctest --test-dir build/lua -V

cmake -S examples/csharp -B build/csharp -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/csharp
ctest --test-dir build/csharp -V
```

Both projects use [the same offline driver](../sdk/examples/lua/offline.cpp).
It loads the compiled ASI into a test process, supplies a small host table,
and calls the registered callback. The real Lua interpreter or .NET runtime
executes the supplied script. The driver uses a fixed test build number.
Expected output includes the following lines for each load.

```text
Lua tick 1 | build 1794606036 | calls 1
Lua tick 600 | build 1794606036 | calls 600
C# tick 1 | build 1794606036 | calls 1
C# tick 600 | build 1794606036 | calls 600
```

The tests cover incompatible ABI versions, a short table, missing files or
host functions, blocked loads and ticks, failed registration and retry,
duplicate load, unregistration and two load/unload cycles. Lua tests also
cover malformed or oversized source, a
wrong return type, memory exhaustion, loop limits and disabled libraries.
These checks require no game installation. They cannot verify game compatibility.

## Files and lifecycle

For an offline story-mode test, put one complete set of files together in
`Larp\mods\ScriptHookVI\plugins\`. The ASI looks beside its own module for the other files.
Keep the original file names. Leave the test executables in the build folder.

| Build directory | Files | Runtime requirement |
| --- | --- | --- |
| `build/lua` | `LuaBridge.asi`, `LuaBridge.lua`, `Lua-LICENSE.txt` | Lua 5.4.9 is statically linked |
| `build/csharp` | `CSharpBridge.asi`, `CSharpBridge.Managed.dll`, `CSharpBridge.Managed.runtimeconfig.json` | Installed compatible Windows x64 .NET 10 runtime |

Both examples use ABI 1.1 or later within major version 1. They check table
size and required functions, reject blocked loads, and skip blocked ticks.
They expect the host to serialize callbacks and unload. Unload removes the
tick registration before releasing script state. Neither bridge schedules
background work. Never start the CLR from `DllMain`.

### Lua

Edit [LuaBridge.lua](../sdk/examples/lua/LuaBridge.lua) and reload the ASI or
restart the host. A script-only edit does not trigger the ASI file watcher.
The text chunk must return a function taking `tick, build`. Return `nil` on
quiet ticks. Locals captured by the function live until the ASI unloads.

The bridge limits script text to 64 KiB, the Lua allocator to 4 MiB and each
initialization chunk or tick to 50,000 Lua instructions. A Lua error disables
further calls until reload. The instruction count does not bound time inside
a library function. Only a subset of the base library plus math, string,
table and UTF-8 libraries is available. The script has no package loader,
file, OS, coroutine or debug library. Use trusted scripts only.

The [source provenance](../sdk/examples/lua/third_party/README.md) includes
the upstream archive and checksum. Keep the [MIT notice](../sdk/examples/lua/third_party/lua/LICENSE)
with redistributed builds.

### C#

Edit [Script.cs](../sdk/examples/csharp/Script.cs) and rebuild. The bridge
creates a new script instance at load and drops its reference at unload.
`OnTick(ulong tick, uint build)` returns a string or `null`. Managed
exceptions are caught by [Entry.cs](../sdk/examples/csharp/Entry.cs) and
disable subsequent ticks. Keep callbacks short and synchronous. Managed
code runs with the process's permissions and has no execution time limit.

The [native host](../sdk/examples/csharp/bridge.cpp) uses Microsoft's
[.NET hosting APIs](https://learn.microsoft.com/en-us/dotnet/core/tutorials/netcore-hosting).
It closes the initialization context after obtaining the runtime delegate.
The CLR, hostfxr and managed assembly stay resident for the process lifetime,
even when the ASI is unloaded. Restart the process to replace the managed
assembly. A process that already hosts an incompatible CLR may reject startup.
The sample passes a temporary output buffer during dispatch and retains no
native host pointer in the managed script.
