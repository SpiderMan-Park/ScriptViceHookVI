# Offline ASI checker and native lookup

Use Python 3.10 or later. The [checker](../sdk/tools/check.py) uses only the
standard library. It reads ordinary files as bytes or JSON. It never loads an
ASI as a library, executes plugin code, edits a manifest or launches a game.
Run these examples from the package root containing `sdk/` and `data/`.

```powershell
python -B sdk/tools/check.py inspect C:\Games\Larp\mods\ScriptHookVI\plugins
python -B sdk/tools/check.py inspect .\One.asi .\Two.asi --json
python -B sdk/tools/check.py native GET_GAME_TIMER
python -B sdk/tools/check.py native 0x582C0998B0981713 --json
python -B sdk/tools/check.py native VEHICLE --limit 5 --db data/vi.json
```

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
build 1794606036. Capabilities, cross-plugin dependencies and conflicts still
require host evaluation.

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
