# Loading mods on Windows

GameMount.4 needs one runtime file, `ScriptHookVI.dll`. For offline Larp, use this layout.

```text
Larp/
  mods/
    ScriptHookVI.dll
    ScriptHookVI/
      plugins/
        Example.asi
```

Use trusted x64 plugins written for the SHVI ABI or the supported direct imports. A native plugin can register scripts with `scriptRegister` and yield with `scriptWait`. Drop the ASI into `plugins` and restart. The runtime accepts a bare ASI. A bare native ASI needs no editor, external VFS, launcher helper, JSON sidecar or enable file. GTA V binaries use a different ABI.

The plain loader uses the existing validated runner and offline checks. It starts plugins in filename order. A failed load is reported in `shvi.log`. Existing plugins can still opt into [dependency metadata](MANIFESTS.md). The portable test transport continues to require explicit consent from plugins. It never starts a game.

## Loose resources

A script mod can run without resources. A loose resource mod can run without an ASI on the supported Larp profile. Each mod gets a folder under `mods/ScriptHookVI/assets`. Only the game data trees are read.

```text
assets/
  Example/
    stream/
      example.zdd
  AnotherMod/
    platform/
      data/
        example.zmt
```

A single `content` folder between the mod folder and its data trees also works. Choose one layout per folder. Restart after adding or changing files. The runtime opens the original files read-only and holds them while the game uses them. It never builds a second copy of the directory. No registration tool, receipt, title tag or per-mod fingerprint is required. The `assets` directory takes precedence over the older [plugin file service](MOUNT.md) for game routing.

The Windows x64 backend currently targets Scarlett 1.0.2.1 under Larp in offline story mode. It recognizes flat RSC8 streams ending in `.zdd`, `.zfid`, `.zsm` and `.zkit` and PSIN tables ending in `.zmt` below `platform`. The data must already be compatible with the game. The loader checks paths, regular file identity, lengths and basic container headers. It cannot establish whether every internal record is valid or whether a mod is trustworthy. Code under `assets` is never executed. Use a short local path with at most 250 UTF-8 bytes per full resource path. The limits are 4,096 mod directories, 8,192 unique files, 1 GiB per mod and 4 GiB combined.

Mod directories are processed in ordinal name order. The first valid owner keeps a path. Identical tables share one redirect. A differing table or a repeated stream name skips the whole later folder. No rows are spliced into binary tables. Malformed headers, unsafe paths, hard links and missing access skip the affected folder. Check `shvi.log` for `assets:` lines. The backend refuses another VISE Core or VFS owner. Registration of an existing game stream slot is refused. An engine-side failure disables further routing for that session. A cold restart is necessary because already consumed game data cannot be rolled back.

## Plugin authors

`shvi.game_mount` v1 reports game-side observations. `READY` requires a hit on every requested platform redirect and successful registration of every requested stream. Either category can be absent. No observed game state is claimed by an offline file read. `shvi.mount` v1 exposes the files using normalized paths, byte counts, SHA-256 and owner counts. Query both services during active callbacks. An empty title ID and zero external checks are normal for loose resources.

The runtime has no knowledge of character IDs, recipes, custom title archives, skeletons, menus or editor directories. A mod owns its format validation, user interface and any required title preparation. It must independently verify its dependencies. In particular an editor that requires a nonempty title ID must validate that title itself before using loose resources. Never treat an empty title as proof of compatibility.

The experimental resource backend includes MIT-licensed components as described in [NOTICE](../NOTICE.txt). No external VISE runtime is loaded by this feature. [Validation](https://github.com/SpiderMan-Park/ScriptViceHookVI/blob/v2.0.0-rc.4.gamemount.4/docs/VALIDATION.md) separates offline observations from earlier live builds.
