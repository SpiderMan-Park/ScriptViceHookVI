# Windows runners and the session check

GameMount.4 recognizes four Windows x64 runner families for ASI loading. The [loose mod directory](GAME_MOUNT.md) currently works only with Larp. This build was tested with isolated processes and simulated sessions. A runner must support native DLL mods, enable them and actually load `ScriptHookVI.dll`. Only Scarlett 1.0.2.1 (build `1794606036`) has a title profile. The runtime retains the offline guard and requires 30 consecutive offline observations before gameplay callbacks can run.

## Choose one directory

With the runner closed, place a single `ScriptHookVI.dll` in one of its native mod directories. Put trusted ASIs under `ScriptHookVI\plugins` inside that same directory. Installing an ASI beside the DLL can let the runner load it separately.

| Host | Process names | Recognized native mod directory |
| --- | --- | --- |
| `larp` | `larp.exe` | `mods` beside the EXE, `mods` beside its `bin` directory, or `%LOCALAPPDATA%\larp\mods` |
| `vodka` | `vodka.exe` | `mods` beside the EXE or the directory specified by `LARP_MODS_DIR` |
| `darner` | `darner.exe` | `%DARNER_HOME%\mods` when set, otherwise `%LOCALAPPDATA%\darner\mods` |
| `victory` | `victory.exe`, `victory-nvidia.exe`, `victory-amd.exe` | `%VICTORY_HOME%\mods` when set, otherwise `%LOCALAPPDATA%\victory\mods` |

Use absolute drive paths. Both module paths must fit in 1,023 characters. Windows or the runner can impose shorter limits. Network shares, relative paths and a junction at the selected mods directory are unsupported. The extra directory for VODKA is the directory itself. Darner and VIctory home variables designate its parent. Forks can have different loading policies.

The first eligible copy loaded in a process owns startup, including idle and safe mode. Other copies do not merge their plugins, flags or logs. Older runtimes and other frameworks do not share this protection. Keep a single copy and one owner per plugin. `ScriptHookVI\safe_mode.on` in that installation stops automatic startup before title discovery. A legacy `shvi\plugins` tree is selected only if it has ASIs and the primary tree has none.

## Check one session

1. Use matching runtime and SDK versions. Copy `SessionProbe.asi` and `SessionProbe.shvi.json` from `diagnostics` into the active plugins directory. If the archive has only sources, [build the examples](../sdk/examples/native/README.md). Keep other plugins out of this check.
2. Enter offline story mode and play unpaused for at least 120 active ticks. The probe has no UI, hotkeys or save commands.
3. Read `ScriptHookVI\shvi.log` or `shvi\shvi.log` in the selected directory. Confirm the runtime version, host, layout and each milestone below. Logs can contain local paths. Share only the relevant lines.
4. Close the runner and move the diagnostic pair out of the plugins directory when finished. Its manifest disables hot reload for that run.

| Log entry | What it establishes |
| --- | --- |
| `runner: host=… layout=…` | The DLL recognized the location and opened the log. An empty installation stays idle. |
| `SessionProbe PENDING` | The diagnostic plugin registered a tick callback and a cooperative script. |
| `story tick completed: … ticks=1` | The runtime completed its first active dispatch after the offline and readiness gates opened. |
| `SessionProbe PASS` and `story tick completed: … ticks=120` | The script yielded and resumed on the next active tick, the game clock advanced, and the host finished 120 active ticks. |
| `INCOMPLETE`, `FAIL` or no result | Read the reason and earlier log messages. Registration alone does not establish gameplay. |

The standard runtime writes the two tick milestones even without the diagnostic ASI when callbacks run. `drawn` counts overlay frames separately. A session check does not establish overlay visibility, input, unrelated mod compatibility or long-term stability.

The [SDK checker](CHECKER.md) can filter manifests by runner offline. In a plugin, query [host capabilities](SERVICES.md) to distinguish driver families. The same SHVI 1.18 table is used throughout.

Directory references include the [VODKA mod guide](https://github.com/skuza-oss/vodka/blob/v0.7.7/README.md#L118-L126), [ViceHook installation table](https://github.com/0x000NULL/vicehook/blob/v0.14.2/docs/INSTALL.md#L148-L163) and [GHST notes on runner home directories](https://github.com/ghstace/ghst-trainer/blob/df7f50d3d15f26a9f3787328cf58befd21a06d97/README.md#L15-L60).
