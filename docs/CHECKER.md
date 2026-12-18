# Offline ASI checker and native lookup

Use Python 3.10 or later. The [checker](../sdk/tools/check.py) uses only the
standard library. It reads ordinary files as bytes or JSON. It never loads an
ASI as a library, executes plugin code, edits a manifest or launches a game.
Run these examples from the package root containing `sdk/` and `data/`.

```powershell
python -B sdk/tools/check.py inspect C:\Games\Larp\mods\ScriptHookVI\plugins --larp C:\Games\Larp
python -B sdk/tools/check.py inspect .\plugins --runner vodka --json
python -B sdk/tools/check.py inspect .\One.asi --title "C:\Games\Title\game_scarlett_master.exe" --json
python -B sdk/tools/check.py inspect .\One.asi .\Two.asi --json
python -B sdk/tools/check.py native GET_GAME_TIMER
python -B sdk/tools/check.py native 0x582C0998B0981713 --json
python -B sdk/tools/check.py native VEHICLE --limit 5 --db data/vi.json
```

## Select a title for static inspection

Use one of these options with `inspect`. The positional arguments still specify
the plugin files or folders to check.

| Option | Source of the build number |
| --- | --- |
| `--larp <root>` | Read `<root>/game-dir.txt` and inspect the header of `game_scarlett_master.exe` in the configured directory. |
| `--title <file.exe>` | Inspect the header of the supplied local title executable directly. |
| `--build <number>` | Test manifest selection for an explicit numeric key, including synthetic test keys. No title check runs. |
| No option | Use the default key `1794606036` without reading a title. |

The automatic modes require exactly one known match for the PE machine,
build timestamp and image size before inspecting any ASIs. The current
profile covers Scarlett 1.0.2.1. The checker uses the matching build to
evaluate `gameBuild` and `gameBuilds` in plugin manifests. This is a header
check only. It cannot verify code identity, bind game functions or add
support for a different title version.

Keep the installation stable during inspection. `game-dir.txt` must contain
one absolute local directory in UTF-8, with an optional BOM and final
newline. The automatic modes reject parent traversal, device names,
network drives, symbolic links and reparse points along the title and
configuration paths. They also reject hard-linked configuration files.
The title EXE may be a regular hard link, as in a prepared DUET view.

With either automatic mode, JSON includes a `title` object with `scope`
set to `header only`. An unknown or ambiguous profile returns exit code 1,
`title.matched` set to `false`, an `error` and an empty `results` array.
An unsafe path, unreadable configuration or malformed header returns
exit code 2. Neither case falls back to the default key.

## Check a runner

Use `inspect --runner larp`, `--runner vodka`, `--runner darner` or
`--runner victory` to check the host requirements in `capabilities`.
`--larp <root>` selects `larp` automatically and rejects a conflicting
`--runner` with exit code 2. You can combine `--runner` with `--title` or
`--build`. The JSON report includes `runner` whenever a runner is selected.

Each runner satisfies `host.integrated` and its own capability, such as
`host.vodka`. A requirement for a different runner, `host.portable` or
`host.vise` rejects the plugin before it can reserve its ID. For example,
if two plugins named `compass` require `host.vodka` and `host.larp`
respectively, selecting `vodka` leaves the first as a candidate and reports
the second as rejected. The command returns 1 because it reports every
rejection. If two variants match, both still fail the duplicate ID check.

Without `--runner` or `--larp`, the checker leaves all host capabilities
unresolved. Selecting a runner makes no check of its installation, version
or settings. Only a running host can confirm the remaining capabilities.

## Interpret the inspection

A directory contributes its immediate `.asi` files. All paths in one invocation
form one plugin set. Avoid listing the same plugin twice. The JSON report
includes a `results` array and a `rejected` count. A rejection includes a reason.
A candidate identifies a plausible interface for the Windows x64 host.

| Interface | Static evidence |
| --- | --- |
| `shvi` | Named `shvi_plugin_load` export. JSON also lists recognized optional exports and direct imports. |
| `direct` | A registration import from `ScriptHookVI.dll` with `api` set to `auto` or omitted. The plugin must still register when loaded. |
| `vise` | Named `vise_plugin_init` export and an explicit `"api": "vise"` in the neighboring `Name.shvi.json` for `Name.asi`. The host must have a free guest adapter. |

The checker flags GTA V imports from `ScriptHookV.dll`, unknown direct imports,
wrong architecture, invalid PE structures, unsupported entries, malformed or
disabled manifests, and duplicate case-insensitive plugin IDs. Without an
explicit ID it uses the file stem. Manifest compatibility targets ABI 1.18 and
the selected build number. The host resolves cross-plugin dependencies,
conflicts and capabilities outside the selected runner checks.

Static inspection cannot establish safety, actual registration, dependency
availability, matching function signatures or in-game behavior. Dynamically
resolved and delay-loaded imports are outside the check. The parser is
conservative about forwarded entries and unusual layouts. It rejects links
and reparse points at the inspected path, ASIs over 128 MiB, manifests over
64 KiB and directories with more than 4,096 ASIs.

## Interpret native metadata

The default source is [data/vi.json](../data/vi.json), resolved relative to
the tool. Search by case-insensitive name fragment or an exact hexadecimal ID
prefixed with `0x`. Exact names sort first. The default display limit is 20,
adjustable from 1 to 1,000. JSON includes the full match count and the selected
records, with parameter labels, return label, namespace, confidence and deny
flag. The catalog records argument slots separately from parameter labels.
The two counts can differ. A null return label means the table provides no
label. A listed entry carries no guarantee of behavior. A denied entry remains
denied. The tool omits addresses and provides no invocation facility.

Exit code 0 means all inspected files are candidates or the query matched.
Code 1 means at least one rejection or no matches. Code 2 means an invalid
command, query or database. Valid commands support `--json` for output.

## Profiles and package inspection

```powershell
python -B sdk/tools/check.py profile "C:\Games\Title\game_scarlett_master.exe" --json
python -B sdk/tools/check.py inspect build/native --build 1794606036
python -B sdk/tools/survey.py ModA.zip ModB.asi --json
```

The standalone `profile` command prints the same header comparison without
inspecting any plugins. See the [release sample survey](SURVEY.md) for
limits on archive inspection.
