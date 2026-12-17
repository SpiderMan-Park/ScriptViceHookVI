# Optional Lua and C# bridges

Each bridge is a separate Windows x64 ASI. The player runtime still needs just
`ScriptHookVI.dll`. Install a bridge only when using a script written for it.
Both examples support independent scripts, delayed callbacks, read-only pool
counts, on-screen notifications and logging. The script API exposes no game
pointers or general native invocation.

## Build and test

Start at the package root containing `sdk/` and `data/` in an x64 MSVC
developer shell. Use the Windows SDK, CMake 3.24 or later and Ninja. Lua
sources are included. For C# only, put the Windows x64 .NET 10 SDK on PATH,
including its reference and native hosting packs. The C# project uses a local
empty package feed.

```powershell
cmake -S sdk/examples/lua -B build/lua -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/lua
ctest --test-dir build/lua -V

cmake -S sdk/examples/csharp -B build/csharp -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/csharp
ctest --test-dir build/csharp -V
```

## Install

The release SDK includes ready-to-copy files under `bridges/lua/` and `bridges/csharp/`. Use these without building the examples. Custom C# scripts still require a rebuild.

Close Larp. Copy the files for each required bridge into
`Larp\mods\ScriptHookVI\plugins\`. Keep the original file names. Leave test
executables, `checks/` and fixture folders in the build directory. Start
offline story mode and check `Larp/mods/ScriptHookVI/shvi.log`.

| Build directory | Files to copy | Runtime requirement |
| --- | --- | --- |
| `build/lua` | `LuaBridge.asi`, `Lua-LICENSE.txt` and either `LuaBridge.lua` or a `LuaScripts/` directory containing scripts | Lua 5.4.9 is statically linked |
| `build/csharp` | `CSharpBridge.asi`, `CSharpBridge.Managed.dll` and `CSharpBridge.Managed.runtimeconfig.json` from the same build | Compatible Windows x64 .NET 10 runtime |

The legacy single-script entry points still work. Each bridge accepts at most
16 scripts, including the original entry. Exceeding that limit rejects the
bridge. A startup or tick error in one script disables that script and logs
its name. At least one script must initialize successfully. Restart after
editing source or updating companion files.

## Lua example

The optional [LuaBridge.lua](../sdk/examples/lua/LuaBridge.lua) runs first.
Add `LuaScripts/Traffic.lua` next to it. The bridge visits `*.lua` files in
that directory in ordinal path order without descending into subdirectories.
Each script gets its own Lua state. A script must return a function of
`tick, build` and can return a log string or `nil` on each active callback.

```lua
local previous
return function(tick, build)
    shvi.after_ticks(120)
    local count = shvi.count("vehicle")
    if count == nil or count == previous then return end
    previous = count
    local text = string.format("Vehicles: %d", count)
    if not shvi.notify(text, 2000) then return text end
end
```

Only call `shvi` functions inside the tick callback. Each script gets a 64 KiB
source limit, a 4 MiB Lua allocator and 50,000 Lua instructions per initial
chunk or tick. Only text chunks are accepted. The bridge skips linked files.
The instruction count cannot bound time spent in C library calls. Lua has a
restricted base library plus math, string, table and UTF-8. Package loading,
file I/O, OS, coroutine and debug libraries are unavailable. Use trusted
scripts only. The limits provide no security guarantee.

The [source provenance](../sdk/examples/lua/third_party/README.md) records
the Lua archive checksum. Keep the [MIT notice](../sdk/examples/lua/third_party/lua/LICENSE)
with redistributed builds.

## C# example

The existing [Script.cs](../sdk/examples/csharp/Script.cs) receives
`OnTick(ulong tick, uint build)`. To add a script, create
`sdk/examples/csharp/Scripts/Traffic.cs` with the following contents, rebuild
the C# project and copy the three matching output files. The bridge executes
compiled code only. A raw `.cs` file in the plugins directory has no effect.

```csharp
using Sample;

internal sealed class Traffic : ITickScript
{
    private int? previous;

    public string? OnTick(Tick tick)
    {
        tick.AfterTicks(120);
        int? count = tick.Count(Pool.Vehicle);
        if (count is null || count == previous) return null;
        previous = count;
        string text = $"Vehicles: {count}";
        return tick.TryNotify(text, 2000) ? null : text;
    }
}
```

The project includes `Scripts/*.cs`. The bridge runs the legacy entry first,
then concrete `ITickScript` classes ordered by full type name. Supply a
parameterless constructor. Each class gets a fresh instance on plugin load.
Optional `IDisposable.Dispose` runs on failure or normal unload. Keep tick
work short and synchronous. `Tick` is valid only during the current callback.

C# instances share one assembly and CLR. A normal managed exception is caught
per instance. Build errors affect the entire assembly. Infinite loops,
process faults and untrusted code cannot be isolated by this bridge. The CLR,
hostfxr and managed assembly remain resident until process exit. Restart to
replace the assembly. A process using an incompatible CLR may reject startup.

## Callback contract

| Action | Lua | C# |
| --- | --- | --- |
| Read active tick number and build | `tick`, `build` | `tick.Number`, `tick.Build` |
| Run again after N active ticks | `shvi.after_ticks(n)` | `tick.AfterTicks(n)` |
| Count a pool | `shvi.count("ped")`, `"vehicle"`, `"object"` | `tick.Count(Pool.Ped)`, `Pool.Vehicle`, `Pool.Object` |
| Submit a notification | `shvi.notify(text, ms)` | `tick.TryNotify(text, ms)` |
| Stay quiet | Return `nil` | Return `null` |

- Active ticks start at 1. Both bridges require ABI 1.1 or newer within
  major 1, reject blocked loads and ignore blocked ticks. A delay affects only
  the calling script. A delay of 3 at tick 1 schedules tick 4. Valid delays
  are 1 through 36,000. No delay request means run on the next active tick.
- Counts need ABI 1.2 and an available world pool. Unavailable pools yield
  `nil` or `null`. Zero is a valid count. Each bridge queries a requested pool
  at most once per active tick, regardless of how many scripts request it.
- Notifications need ABI 1.11 and presentation support. They accept up to
  256 UTF-8 bytes and durations of 1 to 10,000 ms with a default of 2,000.
  Each script can submit one successful notification per active tick. A true
  return means the host accepted it. Use log text as a fallback.
- Log messages use up to 1,024 UTF-8 bytes. Log and notification text must
  contain no NUL. Invalid log output disables the offending script.
- The host must serialize callbacks and unload. Neither example schedules
  background work. The native entry points register a single tick callback
  per bridge. Unload unregisters it before releasing script state.

## What the tests cover

The [offline driver](../sdk/examples/lua/offline.cpp) loads real ASIs into a
test process and supplies a small host table. The interpreter and CLR run
real scripts. The pool and notification functions are test doubles.

- `lua_lifecycle` and `csharp_lifecycle` exercise two load/unload cycles,
  duplicate loads, missing files, registration failure and retry, blocked
  callbacks and incompatible host tables. The original samples log ticks 1
  and 600, followed by 999 more batches of 600 callbacks with blocked ticks
  in between. This is 600,000 active calls per cycle at accelerated speed,
  with no claim about real-time stability. Lua checks also cover heap and
  instruction limits.
- `lua_scripts` and `csharp_scripts` verify delayed ticks 1, 4 and 7,
  independent observers, script failures, count caching, notification limits,
  blocked ticks and short or old tables. C# fault cases live only in the
  [test assembly](../sdk/examples/csharp/BridgeChecks.cs) under `checks/`.

These checks require no game installation. They do not test on-screen display
or the pools of a running game.
