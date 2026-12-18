"""Offline DUET preflight regression test. Parses PE data without loading it."""
from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import struct
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "sdk/tools"))
import duet


def expect(condition, detail):
    if not condition:
        raise AssertionError(detail)


def image(names):
    """One artificial PE section with just the export records needed for parsing."""
    data = bytearray(2048)
    data[:2] = b"MZ"
    struct.pack_into("<I", data, 60, 64)
    data[64:68] = b"PE\0\0"
    struct.pack_into("<HH12xHH", data, 68, 0x8664, 1, 240, 0x2002)
    struct.pack_into("<H", data, 88, 0x20B)
    struct.pack_into("<I", data, 148, 512)
    struct.pack_into("<III", data, 196, 16, 4096, 768)
    struct.pack_into("<IIII12xI", data, 336, 1536, 4096, 1536, 512, 0x60000020)
    struct.pack_into("<IIIII", data, 532, len(names), len(names), 4160, 4224, 4288)
    for i, name in enumerate(sorted(names)):
        struct.pack_into("<I", data, 576 + 4 * i, 5120)
        struct.pack_into("<I", data, 640 + 4 * i, 4352 + 64 * i)
        struct.pack_into("<H", data, 704 + 2 * i, i)
        offset = 768 + 64 * i
        data[offset:offset + len(name)] = name.encode()
    return bytes(data)


def run(root, guest):
    base = "bin/plugins/DUET"
    kit = base + "/Characters/sample/manifest.json"
    profile = "bin/profiles/1.0.2.1.json"
    native = "bin/profiles/natives.1.0.2.1.json"
    core = "bin/plugins/duet_core/duet_core.dll"
    mount = base + "/Mount"
    loader = "bin/plugins/duet.asi"
    guest_dir = "mods/ScriptHookVI/plugins"
    library = {"schema": 1, "type": "kit", "id": "sample", "overlay": "sample",
               "files": {"stream/m.zkit": "e" * 64, "platform/m.zmt": "a" * 64}}
    title = {"schema": "vise.profile.v1", "build": "1.0.2.1",
             "executable": "game_scarlett_master.exe", "pe_image_size": 184995840,
             "coff_timestamp": "0x6af783d4"}
    with duet.DATABASE.open(encoding="utf-8") as db:
        entries = json.load(db)["natives"]
    catalog = {"schema": "vise.native_map.v1", "build": "1.0.2.1",
               "natives": [{"hash": entry["id"]} for entry in entries.values()]}

    def put(name, data):
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        if isinstance(data, dict):
            data = json.dumps(data)
        path.write_bytes(data.encode() if isinstance(data, str) else data)

    def inspect(status, *codes, target=root):
        output = io.StringIO()
        with redirect_stdout(output):
            rc = duet.main([str(target), "--json"])
        report = json.loads(output.getvalue())
        actual = {issue["code"] for issue in report["issues"]}
        expect(status == report["status"] and set(codes) <= actual, (status, codes, report))
        expect(rc == int(status == "blocked") and report["static_only"] and
               not report["runtime_verified"], report)
        return report

    inspect("blocked", "layout")
    put("clean/bin/larp.exe", b"fixture")
    put("clean/bin/vise_core.dll", image(duet.VISE_CORE))
    put("clean/" + loader, guest)
    put("clean/" + core, image(duet.DUET_CORE))
    put("clean/" + profile, title)
    put("clean/" + native, catalog)
    put("clean/" + base + "/Characters/person/manifest.json",
        {"schema": 1, "id": "person", "type": "npc"})
    clean = root / "clean"
    before = {p: p.read_bytes() for p in clean.rglob("*") if p.is_file()}
    result = inspect("candidate", target=clean)
    expect(result["routes"] == ["bin/plugins"], result)
    expect(before == {p: p.read_bytes() for p in clean.rglob("*") if p.is_file()},
           "inspection changed the test tree")
    put("bin/larp.exe", b"placeholder")
    inspect("blocked", "no_host", "no_editor")
    put("mods/ScriptHookVI.dll", image({"shvi_get_api", "shvi_query_service"}))
    put(guest_dir + "/duet.asi", guest)
    put(guest_dir + "/duet_core/duet_core.dll", image(duet.DUET_CORE))
    inspect("blocked", "guest_opt_in")
    for host in ("host.portable", "host.vise", "host.vodka", "HOST.DARNER", "host.victory"):
        put(guest_dir + "/duet.shvi.json", {"api": "vise", "capabilities": [host]})
        inspect("blocked", "wrong_host")
    put(guest_dir + "/duet.shvi.json", {"api": "vise", "capabilities": ["host.integrated", "host.larp"]})
    inspect("review", "experimental_guest", "no_library")
    put(guest_dir + "/duet.shvi.json", {"api": "vise"})
    inspect("review", "experimental_guest", "no_library")
    put("bin/vise_core.dll", image(duet.VISE_CORE))
    put(loader, guest)
    put(core, image(duet.DUET_CORE))
    inspect("blocked", "guest_ownership", "duplicate_editor", "catalog")
    put(guest_dir + "/duet.shvi.json", {"enabled": False})
    put(profile, title)
    put(native, catalog)
    inspect("review", "inactive_copy")
    put("mods/ScriptHookVI/safe_mode.on", "")
    put(guest_dir + "/duet.shvi.json", {"api": "vise"})
    inspect("review", "inactive_copy")
    put(core, image({"core_tick", "core_init", "core_shutdown"}))
    inspect("blocked", "binary")
    put(core, image(duet.DUET_CORE))
    put(profile, dict(title, build="1.0.2.2"))
    inspect("blocked", "catalog")
    put(profile, title)
    put(native, dict(catalog, natives=catalog["natives"][:2]))
    inspect("review", "id_difference")
    put(native, dict(catalog, natives=2 * catalog["natives"][:1]))
    inspect("blocked", "catalog")
    put(native, catalog)
    put(kit, library)
    put(base + "/title.id", "sample\n")
    inspect("blocked", "inactive_kit", "title_selection", "missing_view")
    view = root / "DUET-data/View"
    view.mkdir(parents=True)
    put("DUET-data/View/game_scarlett_master.exe", "fixture")
    put("game-dir.txt", str(view))
    put(mount + "/stream/m.zkit", "test")
    put(mount + "/platform/m.zmt", "test")
    inspect("blocked", "unindexed_mount")
    put(base + "/active.tsv", "DUET-MOUNT-1\t0-0\n")
    inspect("blocked", "layout")
    meta = (root / mount).stat()
    identity = f"{meta.st_dev & 0xffffffff}-{meta.st_ino & 0xffffffffffffffff}"
    index = f"DUET-MOUNT-1\t{identity}\nsample\t" + "c" * 64 + "\n"
    put(base + "/active.tsv", index + "sample\t" + "d" * 64)
    inspect("blocked", "layout")
    put(base + "/active.tsv", index)
    inspect("blocked", "binary", "vfs_config")
    put("bin/plugins/vise-vfs.asi", image(duet.VISE_PLUGIN))
    cfg = ("[vfs]\nenabled=true\nenable_stream_overrides=true\n"
           "mods_dir=plugins/DUET/Mount\nstream_dir=plugins/DUET/Mount/stream\n")
    put("bin/vise-vfs.ini", cfg.replace("Mount/stream", "Elsewhere"))
    inspect("blocked", "vfs_config")
    put("bin/vise-vfs.ini", cfg)
    data = inspect("review", "inactive_copy")
    expect(data["catalog"]["common_ids"] == 6829 and data["catalog"]["denied_in_sdk"] == 2, data)
    stats = data["libraries"][base]
    expect(stats["mounted_stream"] == 1 and stats["mounted_platform"] == 1, stats)
    put(base + "/title.id", "different")
    inspect("blocked", "unknown_overlay", "character")
    put(base + "/title.id", "sample")
    for name in ("platform/../m.zmt", "platform/aux.zmt", "stream/nested/m.zdd",
                 "platform/m.zmt:ads", "C:/A.zmt", "stream/evil.dll"):
        put(kit, dict(library, files={name: "a" * 64}))
        inspect("blocked", "character")
    put(kit, dict(library, files={"platform/missing.zmt": "a" * 64}))
    inspect("blocked", "missing_asset")
    put(kit, library)
    put("bin/plugins/another.asi", guest)
    inspect("blocked", "renamed_copy")
    put("bin/plugins/forma.asi", "editor")
    inspect("blocked", "editor_conflict")
    put("bin/vise.ini", "[vise]\nplugins_dir=../elsewhere\n")
    inspect("blocked", "custom_directory")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="duet-test-", dir=Path.cwd()) as directory:
        run(Path(directory), Path(sys.argv[1]).read_bytes())
    print("PASS: static DUET host, loader, catalog, mount and duplicate checks")
