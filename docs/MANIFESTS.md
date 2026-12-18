# Plugin manifests

A plugin can declare what it needs before Windows loads its code. The sidecar is optional in the normal Larp runtime. The player still needs only `ScriptHookVI.dll` for the runtime itself.

## Turn a plugin off

For `Compass.asi`, save this as `Compass.shvi.json` beside the ASI in the active plugin directory, normally `Larp/mods/ScriptHookVI/plugins`. Restart the game after changing a manifest.

```json
{
  "enabled": false
}
```

Set `enabled` to `true` to allow it to load again. An omitted field keeps its default. A missing or malformed dependency affects only the plugin that requires it and the plugins downstream of it.

## Declare a dependency

Suppose `MapData.asi` publishes version 1.10.0. Its `MapData.shvi.json` identifies the provider.

```json
{
  "id": "example.map-data",
  "version": "1.10.0"
}
```

The following `Compass.shvi.json` specifies the minimum version of that provider, excludes a conflicting plugin and selects the SHVI entry point.

```json
{
  "id": "example.compass",
  "version": "2.0.0",
  "api": "shvi",
  "minAbi": "1.18",
  "gameBuild": 1794606036,
  "capabilities": ["host.larp", "script_tick", "present"],
  "dependencies": {
    "example.map-data": "1.9.2"
  },
  "conflicts": ["example.legacy-compass"]
}
```

Version components are compared numerically, so 1.10.0 satisfies 1.9.2. Versions are inclusive minima. Use `"*"` when any version will do. The host never searches the network for dependencies.

## Fields

Save a single UTF-8 JSON object of at most 64 KiB. A UTF-8 byte order mark is allowed. All fields are optional. Property names are case-sensitive. Unknown properties, duplicates and incorrect types reject the plugin.

| Field | Type | Meaning when present |
| --- | --- | --- |
| `id` | String | A unique plugin identifier. Defaults to the ASI file stem. |
| `version` | String | Three unsigned decimal components such as `"2.0.1"`. Defaults to `"0.0.0"`. |
| `enabled` | Boolean | Defaults to `true`. Disabled entries do not provide dependencies or veto other plugins. |
| `api` | String | Exactly `"auto"` (default), `"shvi"` or `"vise"`. |
| `minAbi` | String | Required ScriptViceHookVI API major and minimum minor, for example `"1.18"`. The major must match. |
| `gameBuild` | Number | Exact positive build ID reported by the host. The supported Larp profile uses `1794606036`. |
| `gameBuilds` | Array of numbers | RC2 accepts 1 to 32 unique positive build IDs. Use this or `gameBuild`, never both. |
| `capabilities` | Array of strings | Every named host capability must be available. |
| `dependencies` | Object | Map of plugin IDs to minimum versions or `"*"`. Each provider must initialize successfully. |
| `conflicts` | Array of strings | IDs of plugins that cannot run alongside this plugin. |

IDs and capability names use 1 to 64 ASCII characters. Start with a letter or digit and continue with letters, digits, periods, underscores or hyphens. Matching ignores ASCII case. A legacy filename outside this grammar still works with a private ID. Give it an explicit ID if another plugin must reference it. Every array and the dependency map allow up to 128 unique entries. A plugin cannot conflict with itself or list a dependency as a conflict.

Build IDs and version components fit in unsigned 32-bit integers. Write decimal digits without leading zeroes, signs or exponents. The ABI major must be positive. Version ranges, prerelease suffixes and wildcards inside version numbers are unsupported.

## Build and runner variants

A mod author can distribute two ASIs with the same plugin ID when their build sets do not overlap. For example, one portable fixture declares `"gameBuilds": [732, 733]` and the other declares `"gameBuild": 734`. All consumers can keep the same provider ID. The host filters builds before reserving IDs and rejects ambiguous matches. When no variant matches, dependents cannot start. These numbers are test host keys. Only the integrated profile for build 1794606036 is available.

## Interfaces and capabilities

- `auto` accepts the standard `shvi_plugin_load` entry point and compatible legacy direct registrations.
- `shvi` requires `shvi_plugin_load`. See the [plugin guide](PLUGINS.md) for the callback contract.
- `vise` explicitly selects the offline [VISE 1.0 through 1.4 guest subset](VISE.md) and requires `vise_plugin_init`. The runtime declines this path when a separate VISE core already owns it. A VISE guest still needs to check which functions are supported.

Choose the required features individually. The host reports `script_tick`, `diagnostics` and `claims`. Depending on the session, it can also offer `natives`, `resources`, `mount`, `keyboard`, `entities` and `present`. The [mount service](MOUNT.md) requires a verified stage. Check individual native calls and their return values at runtime. VISE capability names such as `fibers` and `overlay_draw` belong to the guest's own capability query.

Use `host.integrated` to require an integrated Windows session. Exactly one of `host.larp`, `host.vodka`, `host.darner` or `host.victory` identifies the [runner](RUNNERS.md). For example, two providers may share the ID `compass` if one requires `host.larp` and the other requires `host.vodka`. The loader filters by runner before reserving the ID. If a third provider requires only `host.integrated`, it overlaps both variants and causes a duplicate ID on those two runners. All requirements in one array apply together.

An external VISE callback host supplies `host.vise`. The cooperative host accepts only plugins explicitly requiring `host.portable`. Neither supplies `host.integrated`. A VISE guest under Larp selects `"api": "vise"` and can require `host.larp`.

## Startup and diagnostics

1. The host reads sidecars only for discovered ASIs in the active directory. Paths in manifests cannot select another binary. Missing files, linked entries, directories in place of files and ambiguous file names are rejected.
2. The planner excludes malformed and disabled plugins. It checks portable host opt-in and VISE guest availability before assigning IDs, so an ineligible plugin cannot reserve an ID or veto another plugin. It then rejects duplicate IDs, host mismatches, missing or outdated providers and dependency cycles. A rejected provider makes all of its consumers unavailable.
3. A conflict declared by either of two otherwise eligible plugins rejects both. All conflict pairs are evaluated together. An absent or ineligible plugin cannot block a healthy one.
4. Providers load before their consumers. Among currently ready plugins, the case-insensitive file name determines order. If a provider fails at initialization, its consumers are skipped. Check `shvi.log` for the earliest failure in the dependency chain.

A sidecar with an invalid manifest never falls back to an unrestricted load. Any `*.shvi.json` in the active directory, even an orphan, disables hot reload for that session. A failed directory scan also disables reload. Restart after editing the directory. Only load plugins you trust. Native ASIs execute with the host's privileges.

For legacy plugins, a reload keeps the same filename-derived ID and default version `0.0.0`. For example, `North.Map.ASI` becomes `north.map`, and `Morning Ride.asi` receives the private ID `@morning ride`.
