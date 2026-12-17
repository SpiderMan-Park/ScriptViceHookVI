# Static ASI compatibility survey

On December 17, 2026 we matched 28 download assets from 24 projects to the SHA-256 digests provided by GitHub. The checker found 32 distinct ASI files across 23 projects. It read the packages in memory without extracting files or executing their code. No third-party downloads are bundled.

| Static classification | Count | Interpretation |
| --- | ---: | --- |
| SHVI entry | 3 | Recognized plugin export. The host ABI, dependencies and behavior still need testing. |
| VISE entry | 12 | The plugin exports VISE initialization and has no SHVI opt-in in this package. Some plugins require newer or more complete VISE hosts. |
| Other | 17 | No recognized registration path or unknown imports. This assessment is specific to this loader. |

These are independent packages. Some include test plugins or multiple ASIs. Avoid enabling VISE guests based on the entry point alone.

## Reproduce with local downloads

```powershell
python -B sdk/tools/survey.py ModA.zip ModB.asi --json
```

The tool reads a matching sidecar next to each ASI in a ZIP. For a standalone ASI it considers only that file. Use [check.py](CHECKER.md) for an installed directory and adjacent manifests. Neither tool can establish trust, a minimum ABI encoded in plugin logic, UI compatibility or in-game behavior.

The survey accepts inputs up to 64 MiB with at most 4,096 members per ZIP. The combined uncompressed ASI and manifest budget is 128 MiB. Only stored or deflated plugins and sidecars are supported. Ambiguous paths, links, traversal and encrypted plugins are refused. Exit code 0 indicates all packages contained candidates, 1 indicates rejections, missing opt-in or no ASI, and 2 indicates an input error.

## Inspected assets

The last column gives the first 12 hex digits of each **download** SHA-256. The checker also reports full digests for each ASI.

| Project and release | File names | Result | SHA-256 prefix |
| --- | --- | --- | --- |
| [kunaiss/GTA-6-Custom-Radio-Station v1.9.0](https://github.com/kunaiss/GTA-6-Custom-Radio-Station/releases/tag/v1.9.0) | `gta6-custom-radio.asi` | VISE entry | `032b85ec52d5` |
| [letilav0/VISE v0.7.1](https://github.com/letilav0/VISE/releases/tag/v0.7.1) | `hello.asi`, `vise-console.asi`, `vise-luau.asi`, `vise-menu.asi`, `vise-mnk.asi`, `vise-vfs.asi` | VISE entry | `fe435141e722` |
| [Lechefdev/chiev-vi v0.7.6](https://github.com/Lechefdev/chiev-vi/releases/tag/v0.7.6) | `trainer.asi` | SHVI entry | `9cfd19f04d18` |
| [iMex6K/FlyingCarsGTAVI v1.1.0](https://github.com/iMex6K/FlyingCarsGTAVI/releases/tag/v1.1.0) | `FlyingCars.asi` | VISE entry | `ba80684e4321` |
| [KingofKFCJamal/Fight-Club-GTA6 v1](https://github.com/KingofKFCJamal/Fight-Club-GTA6/releases/tag/v1) | `FightClub.asi` | No entry match | `4fb86ab0acc1` |
| [Galacticlink/Friendzone v1.3.6](https://github.com/Galacticlink/Friendzone/releases/tag/v1.3.6) | `Kerosene.asi` | No entry match | `a412ff3bd18b` |
| [FeelFried/GTA-VI-online-Radio-MOD 32_slots_release](https://github.com/FeelFried/GTA-VI-online-Radio-MOD/releases/tag/32_slots_release) | `gta6-custom-radio.asi` | VISE entry | `7866f279a8cc` |
| [bagelshootingvertigo/vise-discord v0.5.0](https://github.com/bagelshootingvertigo/vise-discord/releases/tag/v0.5.0) | `vise-discord.asi` | VISE entry | `2de9a975f574` |
| [rdj415/LeonidaTools v0.9.1-leonida.7](https://github.com/rdj415/LeonidaTools/releases/tag/v0.9.1-leonida.7) | `LeonidaTools.asi` | No entry match | `0c5db0c2a339` |
| [Dowflamingow/apple-music-radio-gta6 v1.0.0](https://github.com/Dowflamingow/apple-music-radio-gta6/releases/tag/v1.0.0) | `apple-radio.asi` | VISE entry | `45b225f882fe` |
| [ras-rap/gta6-rpc v1.2.1](https://github.com/ras-rap/gta6-rpc/releases/tag/v1.2.1) | `GTA6RPC.asi` | No entry match | `4871b25ca6ba` |
| [nanoeray/TurkceYama v1.0.2](https://github.com/nanoeray/TurkceYama/releases/tag/v1.0.2) | `TurkceYama.asi` | No entry match | `2ff68c8bc621` |
| [nass01900/ProjectShades v2.7.7](https://github.com/nass01900/ProjectShades/releases/tag/v2.7.7) | `ShadesMenu.asi` | Unknown imports | `3c5f9ee7946c` |
| [kingsupreme89/ZoeLife build13](https://github.com/kingsupreme89/ZoeLife/releases/tag/build13) | `zoelife.asi` | SHVI entry | `7ee7344f3b83` |
| [ianjos1993/TekilaMapVI v0.5.4](https://github.com/ianjos1993/TekilaMapVI/releases/tag/v0.5.4) | `tekila_map.asi` | SHVI entry | `e559e921ab3a` |
| [Squirtles/squirtles-viper v1.0.0](https://github.com/Squirtles/squirtles-viper/releases/tag/v1.0.0) | No ASI | No ASI | `b6d6d9763bf4` |
| [SuperReshui/LeonidaInteractiveMap v1.0.0](https://github.com/SuperReshui/LeonidaInteractiveMap/releases/tag/v1.0.0) | `LeonidaNativeMap.asi` | No entry match | `6245d97a78a4` |
| [wuruoye/GTA6-Mods v1.0.0](https://github.com/wuruoye/GTA6-Mods/releases/tag/v1.0.0) | `AlwaysNonLethal.asi` | No entry match | `9dfa3937a092` |
| [wuruoye/GTA6-Mods v1.0.0](https://github.com/wuruoye/GTA6-Mods/releases/tag/v1.0.0) | `AutosaveRing.asi` | No entry match | `8e72ca453e5d` |
| [wuruoye/GTA6-Mods v1.0.0](https://github.com/wuruoye/GTA6-Mods/releases/tag/v1.0.0) | `HiddenMapBlips.asi` | No entry match | `b6f61fba1b07` |
| [wuruoye/GTA6-Mods v1.0.0](https://github.com/wuruoye/GTA6-Mods/releases/tag/v1.0.0) | `SaveStudio.asi` | No entry match | `c293c89a5376` |
| [wuruoye/GTA6-Mods v1.0.0](https://github.com/wuruoye/GTA6-Mods/releases/tag/v1.0.0) | `WantedManager.asi` | No entry match | `a529b917ad0a` |
| [ItsMarwan/GTA6DiscordRPC v0.1.1](https://github.com/ItsMarwan/GTA6DiscordRPC/releases/tag/v0.1.1) | `GTA6DiscordRPC.asi` | No entry match | `1e78b7503932` |
| [Zichun18-fk/gta-native-subs v1.3.1](https://github.com/Zichun18-fk/gta-native-subs/releases/tag/v1.3.1) | `gtasubs.asi` | No entry match | `08580a68e5b7` |
| [Alexd13trich/gta6-mobile-safehouse-rv v1.0.1](https://github.com/Alexd13trich/gta6-mobile-safehouse-rv/releases/tag/v1.0.1) | `MobileSafehouseRV.asi` | No entry match | `88f386a8439e` |
| [Mrs-Brittney/dualsense-bridge-jaxe 2.0.2](https://github.com/Mrs-Brittney/dualsense-bridge-jaxe/releases/tag/2.0.2) | `DualSenseBridge.asi` | No entry match | `eef87510fef4` |
| [c4k3ss/GTA-VI-Spotify-Radio v0.3.2](https://github.com/c4k3ss/GTA-VI-Spotify-Radio/releases/tag/v0.3.2) | `vi_radio.asi` | No entry match | `851053328991` |
| [trevaun23/ViceNet 2.1.47](https://github.com/trevaun23/ViceNET/releases/tag/2.1.47) | `ViceNet.asi` | VISE entry | `7f0340df985a` |
