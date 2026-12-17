# Read-only data packs

An ASI can request a named data file from the optional `shvi.resources` service. A pack contains a manifest and ordinary files. The service indexes file metadata at session start and reads payload bytes only when a plugin asks for them. It never executes pack contents, writes game files, intercepts file access, or redirects game assets. The consuming ASI decides how to interpret the bytes.

## A small pack

Use the `packs` directory under the host's selected ScriptHookVI data root. A normal single-DLL layout looks like this.

```text
mods/
  ScriptHookVI.dll
  ScriptHookVI/
    packs/
      city/
        pack.json
        data/
          title.txt
    plugins/
      reader.asi
```

If the host selects the legacy `shvi` data root, its `packs` directory is used instead. A missing directory simply produces an empty catalog. The service does not create directories. Change packs between sessions and restart the host to rebuild the catalog.

For this example, put the UTF-8 text `City guide` in `data/title.txt` and give `city/pack.json` the following contents.

```json
{
  "format": 1,
  "id": "city",
  "version": "1.0.0",
  "enabled": true,
  "priority": 10,
  "files": {
    "ui/title": "data/title.txt"
  }
}
```

A second pack can depend on the first and override the same logical key. The following example requires a specific game build and a matching version of `city`. It belongs in a sibling directory named `city-night` with its own `title.txt`.

```json
{
  "format": 1,
  "id": "city-night",
  "version": "1.1.0",
  "game_build": 1794606036,
  "requires": {"city": "1.0.0"},
  "priority": 20,
  "files": {"ui/title": "title.txt"}
}
```

## Manifest rules

Use a UTF-8 JSON object. Unknown fields and duplicate names are rejected. Write non-ASCII filenames directly in UTF-8. The manifest accepts an optional UTF-8 BOM.

| Field | Meaning |
| --- | --- |
| `format` | Required integer `1`. |
| `id` | Required. Must equal the directory name. Up to 63 lowercase ASCII letters, digits, dots, underscores or hyphens. Start with a letter or digit and do not end with a dot. |
| `version` | Required string of three decimal integers, such as `2.1.0`. Maximum 31 bytes. Leading zeroes, suffixes and ranges are unsupported. |
| `enabled` | Optional boolean, default `true`. A disabled pack provides no files and cannot satisfy a dependency. |
| `priority` | Optional signed 32-bit integer, default `0`. Higher values take precedence. |
| `game_build` | Optional positive 32-bit integer matching the host's exact game build. If the host reports an unknown build, only packs omitting this field qualify. |
| `requires` | Optional object from package ID to exact version string or `"*"` for any active version. Dependencies may be transitive. |
| `files` | Required object mapping logical keys to relative file paths. An empty object is valid for a grouping pack. |

A logical key has at most 191 bytes. Each slash-separated segment follows the ID character rules. Keys are case-sensitive. Physical paths are relative to the pack directory and use forward slashes. A path may contain up to 16 components and 1,024 UTF-16 code units. Windows device names, empty segments, traversal, absolute paths, streams, trailing dots or spaces and leading spaces are rejected.

The host accepts local drive paths only. It checks each directory and file for reparse points and verifies normalized handle paths. Pack files must be ordinary disk files with one link. The manifest and payload files cannot be hard links. Common program and script suffixes such as `.asi`, `.dll`, `.exe` and `.lua` are rejected. Treat all payloads as untrusted data and validate the content in your reader.

## Selection and limits

- The scanner visits pack directories in ordinal filename order, independently of directory enumeration order.
- A pack with a malformed manifest, missing resource, unavailable dependency, incompatible version or cycle provides no entries. A dependency cannot implicitly enable another pack.
- For each key, higher priority wins. Equal priorities use the lexicographically smallest ASCII pack ID. Dependencies do not imply precedence.
- Each active provider remains visible through `entry`. The first entry for a key is the winner. An unreadable winner never silently falls back to another pack.
- The catalog accepts 2,048 pack directories, 64 KiB per manifest, 16 MiB of manifests in total, 64 dependencies per pack, 256 files per pack and 32,768 candidate files in total. Exceeding the directory count rejects the scan. Other exhausted budgets reject the corresponding pack. A rejected candidate can consume scan budget.
- Reads accept up to 1 MiB per call. The host keeps metadata in memory and does not cache payloads. Schedule substantial disk reads away from time-sensitive frame callbacks.

## SDK

Add `sdk/include` to the compiler's include path. The public headers are `sdk/include/shvi/services.h` and `sdk/include/shvi/resources.h`. A C or C++ ASI can discover the service without linking an import library. Resolve it after the runtime has loaded and release all uses before the ASI or runtime unloads. The original SHVI function table is unchanged.

```c
#include <shvi/services.h>
#include <shvi/resources.h>

/* Read one small text file into caller-owned storage, reserving a byte for NUL. */
int read_title(char* text, uint32_t capacity) {
    const shvi_resources_v1* svc;
    shvi_resource_info_v1 item;
    uint32_t copied = 0;
    int rc;
    if (!text || !capacity) return SHVI_E_INVALID_ARG;
    text[0] = '\0';
    svc = (const shvi_resources_v1*)shvi_find_service(
        SHVI_RESOURCES_SERVICE, SHVI_RESOURCES_ABI_MAJOR);
    if (!svc || svc->size < sizeof(*svc) || svc->abi_major != SHVI_RESOURCES_ABI_MAJOR)
        return SHVI_E_UNSUPPORTED;
    rc = svc->find("ui/title", &item);
    if (rc != SHVI_OK) return rc;
    if (item.bytes >= capacity || item.bytes > SHVI_RESOURCE_MAX_READ)
        return SHVI_RESOURCE_E_LIMIT;
    rc = svc->read(item.key, item.generation, 0, text, (uint32_t)item.bytes, &copied);
    if (rc != SHVI_OK) return rc;
    text[copied] = '\0';
    return SHVI_OK;
}
```

The service functions are synchronous and thread-safe. Structures are fixed-size v1 copies with NUL-terminated UTF-8 fields. Indexes start at zero.

| Function | Result |
| --- | --- |
| `summary(&s)` | Returns catalog counts and a generation. Check `s.scan_status` and `s.detail` for root-level errors. An inaccessible root leaves an empty diagnostic catalog. |
| `pack(i, &p)` | Returns the folder, manifest ID, version, requested build, priority, dependency count, declared and selected file counts, state and diagnostic. |
| `entry(i, &e)` | Enumerates active providers by key, decreasing priority and ascending pack ID. `selected` marks each winner. `providers` counts all active providers of that key. |
| `find(key, &e)` | Copies the winning record, including its generation, provider ID and 64-bit byte count. |
| `read(key, generation, offset, buffer, capacity, &written)` | Copies up to the remaining bytes. An offset equal to the size succeeds with zero bytes. Larger offsets are invalid. A null buffer is allowed only with zero capacity. |

For a large payload, pass the same generation on each call and advance by `written`. A successful read never appends a terminator. The service sets `written` to zero on failure. Compare generations when combining enumeration results. Discard partial data after a generation change or file error.

### Diagnostics

`SHVI_PACK_ACTIVE` and `SHVI_PACK_DISABLED` describe accepted and intentionally disabled manifests. The remaining states distinguish invalid declarations, wrong builds, dependency failures, cycles, unsafe paths, exhausted limits and unavailable files. Only cycle members receive `SHVI_PACK_CYCLE`. A dependent outside that cycle receives `SHVI_PACK_DEPENDENCY`.

| Status | Meaning |
| --- | --- |
| `SHVI_E_NOT_READY` | The service has not started or has stopped. |
| `SHVI_E_INVALID_ARG` | A pointer, key, capacity combination or offset was invalid. |
| `SHVI_RESOURCE_E_NOT_FOUND` | No active provider or enumeration index matches. |
| `SHVI_RESOURCE_E_STALE` | The generation or file metadata changed, or the selected path disappeared. |
| `SHVI_RESOURCE_E_IO` | The current file or directory could not be read. |
| `SHVI_RESOURCE_E_UNSAFE` | The path, handle type or link policy rejected the operation. |
| `SHVI_RESOURCE_E_LIMIT` | A scan or read exceeded its limit. |
| `SHVI_E_FAILED` | An internal operation failed. |

Each read validates the file identity, size, creation time and last write time against the catalog. This detects ordinary file replacement and edits. It does not authenticate bytes or protect against deliberate metadata preservation. Restart after changing a pack. Never execute data returned by this API.

## Offline regression test

`tests/resource_service.cpp` uses a private fixture directory. It covers dependency chains and cycles, conflicting priorities, malformed manifests, hard links, NTFS directory junctions, file replacement, binary and UTF-8 reads, concurrent shutdown and 512 providers. The fixture needs a writable local Windows volume supporting hard links and directory junctions. It uses no game files.
