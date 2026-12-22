"""Build and audit the Windows player and developer archives."""

import argparse
from hashlib import sha256
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from pack_sources import FIXED_TIME, ROOT
from verify_package import inspect_pe, verify


def sdk_files(folder: Path, bridges: bool = False, probe: bool = False) -> dict[str, Path]:
    manifest = ROOT / "tools/sdk_files.txt"
    names = manifest.read_text(encoding="utf-8").splitlines()
    if names != sorted(set(names)):
        raise ValueError("The SDK file list must be sorted and unique")
    for name in names:
        path = ROOT / name
        if (not name.startswith("sdk/") or ".." in path.parts or "\\" in name or ":" in name
                or path.relative_to(ROOT).as_posix() != name or path.resolve() != path):
            raise ValueError(f"Invalid SDK path {name}")
    names.extend(["LICENSE", "NOTICE.txt", "data/LICENSE", "data/vi.json",
                  "third_party/vise/LICENSE", "third_party/vise/include/vise.h"])
    names.extend(f"docs/{doc}.md" for doc in (
        "PLUGINS", "SERVICES", "RESOURCES", "MANIFESTS", "SCRIPTING", "CHECKER", "PACKS", "DUET",
        "SURVEY", "MOUNT", "GAME_MOUNT", "VISE", "THIRD_PARTY_TESTS", "RUNNERS", "RC5", "RC5.zh-CN"))
    result = {name: ROOT / name for name in names}
    result["tests/public_plugin.cpp"] = ROOT / "tests/public_plugin.cpp"
    result["README.md"] = ROOT / "docs/SDK.md"
    result["lib/x64/ScriptHookVI.lib"] = folder / "ScriptHookVI.lib"
    if probe:
        result["diagnostics/SessionProbe.asi"] = folder / "native/SessionProbe.asi"
        result["diagnostics/SessionProbe.shvi.json"] = ROOT / "sdk/examples/native/SessionProbe.shvi.json"
    if bridges:
        for kind, names in {
            "lua": ("LuaBridge.asi", "LuaBridge.lua", "Lua-LICENSE.txt"),
            "csharp": ("CSharpBridge.asi", "CSharpBridge.Managed.dll",
                       "CSharpBridge.Managed.runtimeconfig.json"),
        }.items():
            for name in names:
                result[f"bridges/{kind}/{name}"] = folder / kind / name
    return result


def write_bundle(path: Path, files: dict[str, Path]) -> None:
    if len({name.casefold() for name in files}) != len(files):
        raise ValueError("Duplicate archive destination")
    with ZipFile(path, "w") as archive:
        for name, source in sorted(files.items()):
            if not source.is_file() or source.resolve() != source:
                raise ValueError(f"Unexpected input {source}")
            data = source.read_bytes()
            if name == "diagnostics/SessionProbe.asi":
                info = {}
                entries = {"shvi_plugin_load", "shvi_plugin_unload"}
                inspect_pe(data, info, entries)
                if set(info["exports"]) != entries:
                    raise ValueError("Missing SessionProbe entry points")
            elif name in {"bridges/lua/LuaBridge.asi", "bridges/csharp/CSharpBridge.asi",
                        "bridges/csharp/CSharpBridge.Managed.dll"}:
                if not data.startswith(b"MZ"):
                    raise ValueError(f"Invalid bridge image in {name}")
            elif name not in {"ScriptHookVI.dll", "lib/x64/ScriptHookVI.lib"}:
                data.decode("utf-8")
                if b"\0" in data:
                    raise ValueError(f"Binary data in {name}")
            info = ZipInfo(name, FIXED_TIME)
            info.create_system = 3
            info.external_attr = 0o100644 << 16
            archive.writestr(info, data, compress_type=ZIP_DEFLATED, compresslevel=9)
    with ZipFile(path) as archive:
        if archive.testzip() or archive.namelist() != sorted(files):
            raise ValueError("Invalid archive")
        for name, source in files.items():
            if archive.read(name) != source.read_bytes():
                raise ValueError(f"File mismatch: {name}")
    print(f"{sha256(path.read_bytes()).hexdigest()}  {path.name}  ({len(files)} files)")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build/release")
    parser.add_argument("--out", type=Path, default=ROOT / "dist")
    parser.add_argument("--probe", action="store_true",
                        help="include the optional SessionProbe ASI from BUILD/native in the SDK")
    parser.add_argument("--bridges", action="store_true",
                        help="include the tested Release bridge files from BUILD/lua and BUILD/csharp")
    args = parser.parse_args()
    folder = args.build.resolve(strict=True)
    dll = folder / "ScriptHookVI.dll"
    verify(dll)
    sdk = sdk_files(folder, args.bridges, args.probe)
    dest = args.out.resolve()
    dest.mkdir(parents=True, exist_ok=True)
    write_bundle(dest / "ScriptViceHookVI-Runtime.zip", {"ScriptHookVI.dll": dll})
    write_bundle(dest / "ScriptViceHookVI-SDK.zip", sdk)


if __name__ == "__main__":
    main()
