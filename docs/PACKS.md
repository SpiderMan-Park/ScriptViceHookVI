# Offline data pack checker and DUET importer

Use [packs.py](../sdk/tools/packs.py) with Python 3.10+ on Windows. It reads files from disk and builds an optional **new staging directory**. No game process, plugin or installer runs. The output follows the existing [read-only data pack](RESOURCES.md) format. A compatible ASI must request the keys and interpret their bytes.

## Check and stage ordinary packs

Run from the directory containing `sdk/`. The SDK includes a working demo pack.

```powershell
python -B sdk/tools/packs.py check sdk/examples/native/packs
python -B sdk/tools/packs.py check sdk/examples/native/packs --out DemoStage
python -B sdk/tools/packs.py check DemoStage/packs --json
```

Pass the directory **containing** the individual packs. The checker validates manifests, SHA-256 hashes the active payloads, checks dependency versions and cycles, and lists competing providers with the winning ID for each key. Higher priorities win, followed by the lexicographically smallest ID. Ordinary overrides are preserved so plugins can still enumerate providers. Competing full `.zmt` tables with different hashes under one key are rejected, regardless of priority. Disabled packs are omitted. Any failure stops the batch.

For example, put the following manifest in `Source/city/pack.json`. Place your own data beside it as `car.json` and `locations.json`, then run `python -B sdk/tools/packs.py check Source --out CityStage`.

```json
{
  "format": 1,
  "id": "city",
  "version": "1.0.0",
  "files": {
    "vehicles/city/colors": "car.json",
    "maps/city/landmarks": "locations.json"
  }
}
```

A reader can use `shvi.resources` to find `maps/city/landmarks` and read it by generation. The checker treats payloads as opaque bytes. It cannot verify vehicle or map semantics.

## Import DUET schema 1 characters

```powershell
python -B sdk/tools/packs.py duet Characters --metadata-only --json
python -B sdk/tools/packs.py duet Characters --out CharacterStage
python -B sdk/tools/packs.py check CharacterStage/packs --json
```

Each child directory must have a `manifest.json` with a supported schema, type, ID, version, sex and target list. Only the intersection with the SHVI pack ID and version grammar is accepted. In particular, use lowercase IDs of up to 63 characters and a numeric three-part version. All generated packs are pinned to `--build` (default `1794606036`). Setting this option does not add game support.

| Source | Staged logical keys |
| --- | --- |
| All types | `characters/<id>/manifest` and `characters/<id>/index` |
| `npc` | The original manifest contains the model reference. |
| `preset` | `characters/<id>/preset` preserves the UTF-8 `preset.txt` bytes. |
| `kit` | `characters/<id>/kit` preserves `kit.json`. Each declared asset gets a separate key. |

A kit needs a schema 1 recipe, a matching base rig and protagonist, a corresponding model `.zkit`, and at most 253 named assets in `content/`. The importer checks declared files and rejects missing, undeclared, empty or mismatched payloads. It validates the asset names and hashes, without evaluating the complete appearance recipe. Preview images, documentation and installer files are excluded.

The UTF-8 index contains `schema`, `id`, `type`, `assets` and `external_title`. For each lowercased source path, `assets[path]` gives a `key` and the expected `sha256`. Use that key to retrieve the original bytes. Keys end with the SHA-256 of the lowercase path, so names containing `+` work without ambiguous character substitutions. The paired `characters/<id>/manifest` and `characters/<id>/index` keys are reserved for this convention.

- **Metadata-only inspection** skips content reads. The reported `keys` count estimates the full export. An asset count is a declaration until the full pass verifies hashes. This mode cannot export.
- **Conflicts** are checked across the batch and again when checking multiple compiled packs. Identical path and digest pairs can coexist. Different bytes at one DUET virtual path stop the batch. A second provider cannot shadow a compiled character key. No table records are guessed or merged. Retained DUET metadata is limited to 16 MiB per batch.
- **External titles** remain the responsibility of the title provider. A kit declaring an overlay must include `overlay/manifest.json` in `duet.titleview.v1` format. The importer checks the declared operations for valid ranges and total length. The index records `title_id` and the external source and target hashes. Different title IDs or incompatible declarations are rejected. To compare source declarations against a trusted list, pass `--baseline trusted.json` with a JSON object mapping each title path to its expected 64-digit SHA-256. A missing or mismatched digest refuses the batch. No delta or actual title file is opened, patched or verified by this comparison.

This tooling does not start DUET, provide VISE-VFS, generate `title.id`, redirect game reads, or change a character in the game. A successful check establishes only the offline data contract.

## Output and recovery

Choose an absent directory outside the source, with an existing parent. Use a simple relative path or an absolute local path without `..` components. Work from a private, stable folder and leave inputs unchanged until completion. File links, reparse points, unsafe paths and common program suffixes are rejected. The tool checks source identity and streams content again at export. Hashes detect mismatches against declared values. The tool does not authenticate authors or protect against an actor racing to replace directories.

The exporter creates `<stage>/report.json` with per-key sizes and hashes and renames `.pending` to `packs` only after writing the complete set. A failed run may leave a private incomplete directory. Only use a stage from a successful exit with a final `packs` subdirectory. Run again with a fresh destination. Existing destinations are never reused. The checker honors the runtime's pack and manifest budgets, including the re-encoded output manifest sizes.

For an offline plugin session, check the combined set before putting selected pack directories under `Larp/mods/ScriptHookVI/packs` with Larp closed. Keep `report.json` outside that folder. Restart to rebuild the resource catalog. Exit code 0 means the preflight or staging operation succeeded, 1 indicates rejected data or an I/O failure, and 2 indicates incorrect command arguments. Use `--json` for a machine-readable summary or error.

## Compare or stage loose files

The [mount tool](../sdk/tools/mount.py) accepts an ordinary SHVI pack directory (`check`) or schema 1 character library (`duet`). It hashes files, compares an existing directory or constructs a new standalone `Mount/` tree. The [mount service](MOUNT.md) reads this tree for participating plugins. The game still needs a separate integration. Never point the exporter at a live DUET tree. It does not update VISE settings, register a game device, modify archives or apply deltas.

```powershell
python -B sdk/tools/mount.py duet Characters --against ExistingMount
python -B sdk/tools/mount.py duet Characters --title-view PreparedTitle --out NewCharacterStage
python -B sdk/tools/mount.py check Source --out NewWorldStage
```

For standalone packs, use explicit keys such as `vfs/stream/car.zdd` or `vfs/platform/maps/landmarks.zmt` mapped to your own data files. Plain logical keys outside `vfs/` stay private to SHVI. The tool can also resolve compiled character indexes. It recognizes simple stream names, platform and common subdirectories, and a limited set of data suffixes. Path checks do not validate formats or vehicle and map behavior.

The stage accepts up to 8,192 files. Two providers targeting the same path must agree on the hash, even if one has higher priority. Success publishes a new `Mount/` and records the source IDs and hashes in `receipt.json`. Compare mode checks each expected file and tolerates extra files. A kit requiring a title overlay needs a prepared target view before export. The tool can compare expected target hashes for `packs.rpf` and `data/*.ttpf` in that view. Those files never enter the loose tree. The default title read rate is 48 MiB/s. A successful comparison cannot demonstrate that the running game read these files.
