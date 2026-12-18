# Read-only loose files

For the independent Windows build, [drop loose assets directly](GAME_MOUNT.md).
The staged workflow below remains available to plugins that use it explicitly.
An assets folder takes precedence for game routing. Leave it absent when testing this older example.

Use `shvi.mount` v1 to read staged character, vehicle or map data by virtual path. The service is built into the single runtime DLL and requires no external VFS for its own reads. Only plugins and hosts that call this API see the files. The game still needs a separate resource integration to consume them. The service does not intercept file operations, merge game tables, patch title data or replace VISE-VFS.

## Try the included example

From the extracted SDK, build the [native examples](../sdk/examples/native/README.md) and run the following command in a private working directory containing the extracted SDK. Choose a new destination.

```powershell
python -B sdk/tools/mount.py check sdk/examples/native/stage --out DemoStage
```

The sample contains a single plain text asset. With Larp closed, put the matching `receipt.json` and `Mount` directory together inside the active `mods/ScriptHookVI` folder. Keep the rest of that folder, including any plugins and settings. If it already contains a stage, keep that pair intact and test in a separate environment. Do not mix files from different stages or overwrite a DUET-managed directory.

```text
mods/
  ScriptHookVI.dll
  ScriptHookVI/
    receipt.json
    Mount/
      common/example/message.dat
    plugins/
      MountReader.asi
      MountReader.shvi.json
```

After startup, [MountReader](../sdk/examples/native/MountReader.cpp) logs the number of verified files, the first path and how many bytes it read. The example requires the `mount` capability, so the loader skips it if the stage fails verification. Keep that requirement in the [manifest](MANIFESTS.md) for a plugin that cannot operate without a stage. A plugin with an optional dependency can inspect the summary to diagnose problems.

## Service contract

Include [mount.h](../sdk/include/shvi/mount.h) and [services.h](../sdk/include/shvi/services.h). Query `shvi_find_service(SHVI_MOUNT_SERVICE, 1)` and check for a null pointer, major version and table size. The DLL owns the table. Records and the destination buffer belong to the caller.

1. Call `summary(&s)`. A session can supply diagnostics even with no stage. Check both the function result and `s.scan_status` before using the catalog. An absent pair is normal. A partial pair or build mismatch publishes zero files. The textual reason is in `s.detail`.
2. Enumerate with `entry(i, &record)` for indices from zero to `s.file_count - 1`, in ordinal path order. Use `find("stream/example.zdd", &record)` for direct access. Paths use lowercase ASCII and forward slashes. Use the path returned by the service.
3. Pass `record.path`, `record.generation`, a byte offset, destination, capacity and an output count to `read`. Read at most 1 MiB per call. A successful zero-byte read indicates EOF. Process only the returned number of bytes. Never combine chunks from different generations.
4. On an error, discard partial results. A changed file or old generation returns `SHVI_MOUNT_E_STALE`. On failure the count is zero and the destination buffer is unchanged. Stop all background reads before plugin shutdown. Restart the host to rebuild the catalog.

## Integrity and limits

The [stage compiler](PACKS.md) resolves identical assets by hash and refuses conflicting definitions of the same path. Export uses up to 8,192 files, 32,768 owner records, 16 GiB per file, 64 GiB total and an 8 MiB receipt. Paths are limited to 240 bytes under `stream/`, `platform/` or `common/`. Only a limited set of data suffixes is accepted. A supported suffix cannot prove that a file is valid game data.

Startup validates the build, receipt contents, directory tree and SHA-256 of every listed file. Extra or missing assets, links and malformed paths invalidate the stage. Large stages increase startup time. Reads verify the affected 256 KiB blocks before returning bytes. Hashes detect changes against the receipt. They do not authenticate its author. Use a trusted, stable local directory.

External title comparisons in the receipt record the compiler's previous checks. The runtime never reads or mounts the external title tree. Keep one owner for any game-side resource path. The portable host exercises file I/O and lifecycle only.
