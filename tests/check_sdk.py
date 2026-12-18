"""Exercise the SDK checker against offline test fixtures, without loading any ASI."""
import contextlib
import importlib.util
import io
import json
import os
from pathlib import Path
import sys
import struct
from types import SimpleNamespace
from zipfile import ZipFile
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[1]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "sdk/tools"))
import survey
spec = importlib.util.spec_from_file_location("checker", ROOT / "sdk" / "tools" / "check.py")
checker = importlib.util.module_from_spec(spec)
spec.loader.exec_module(checker)


def expect(ok, description):
    if not ok:
        raise AssertionError(description)


def cli(*args):
    output = io.StringIO()
    with contextlib.redirect_stdout(output):
        result = checker.main([*map(str, args), "--json"])
    return result, json.loads(output.getvalue())


def check_title_selection(service, header):
    """Use an in-memory game-dir.txt and title header. Never run an executable."""
    folder = service.absolute().parent
    title = folder / checker.TITLE_IMAGE
    config = folder / "game-dir.txt"
    cfg = (str(folder) + "\r\n").encode("utf-8-sig")
    data = bytearray(header)
    original_info, original_read, original_open = checker.info, checker.read, Path.open
    meta = SimpleNamespace(st_mode=service.stat().st_mode, st_nlink=1)

    def attrs(path):
        if path == config:
            return meta
        if path == title:
            return service.stat()
        if path == folder / "junction":
            raise ValueError("link or reparse point refused")
        if path not in (service, service.with_suffix(".shvi.json"), folder, *folder.parents):
            raise AssertionError(f"unexpected filesystem access: {path}")
        return original_info(path)

    def read(path, limit):
        return cfg if path == config else original_read(path, limit)

    def open_file(path, *args, **kwargs):
        return io.BytesIO(data) if path == title else original_open(path, *args, **kwargs)

    with patch.object(checker, "info", attrs), patch.object(checker, "read", read), \
            patch.object(Path, "open", open_file):
        rc, direct = cli("inspect", service, "--title", title)
        expect(rc == 0 and direct["title"]["matched"] and direct["title"]["scope"] == "header only", direct)
        configured = (rc, {**direct, "runner": "larp"})
        expect(cli("inspect", service, "--larp", folder) == configured, "configured header differs")
        expect(cli("inspect", service, "--larp", folder, "--runner", "larp") == configured, configured)
        with patch.object(checker, "selected_title", side_effect=AssertionError("read conflicting title")):
            rc, report = cli("inspect", service, "--larp", folder, "--runner", "vodka")
            expect(rc == 2 and "--larp" in report["error"], report)
        with patch.object(checker, "object_file", return_value={"capabilities": ["host.vodka"]}):
            rc, report = cli("inspect", service, "--larp", folder)
            expect(rc == 1 and "host.vodka" in report["results"][0]["reason"], report)
            rc, report = cli("inspect", service, "--title", title, "--runner", "vodka")
            expect(rc == 0 and report["runner"] == "vodka" and report["title"] == direct["title"], report)
        with patch.object(checker, "object_file", return_value={"gameBuild": 732}):
            rc, report = cli("inspect", service, "--build", 732)
            expect(rc == 0 and "title" not in report, report)
            expect(cli("inspect", service)[0] == 1, "default build changed")
            expect(cli("inspect", service, "--title", title)[0] == 1, "wrong title variant")
            struct.pack_into("<I", data, 72, 732)
            with patch.object(checker, "inspect", side_effect=AssertionError("inspected an unknown title")):
                rc, report = cli("inspect", service, "--larp", folder)
                expect(rc == 1 and not report["results"] and report["title"]["gameBuild"] == 732
                       and not report["title"]["matched"] and "error" in report, report)
            with patch.object(checker, "PROFILES", (("fixture", (0x8664, 732, 184995840)),)):
                rc, report = cli("inspect", service, "--larp", folder)
                expect(rc == 0 and report["title"]["profile"] == "fixture", report)
            data[:] = header
        with patch.object(checker, "PROFILES", checker.PROFILES * 2):
            rc, report = cli("inspect", service, "--title", title)
            expect(rc == 1 and not report["results"] and report["title"]["profile"] is None, report)
        expect(cli("inspect", service, "--build", 0)[0] == 2, "invalid numeric build")
        expect(cli("inspect", service, "--title", service)[0] == 2, "non-title name")
        meta.st_nlink = 2
        expect(cli("inspect", service, "--larp", folder)[0] == 2, "linked config file")
        meta.st_nlink = 1
        for unsafe in ("", "relative", str(folder / ".."), str(folder / "junction"), str(title),
                       str(folder / "NUL"), str(folder) + ":stream", str(folder) + "\nother",
                       str(folder) + "\x00", r"\\host\share", r"\\.\PhysicalDrive0", r"\\?\C:\Title"):
            cfg = unsafe.encode()
            rc, report = cli("inspect", service, "--larp", folder)
            expect(rc == 2 and "error" in report, (unsafe, report))
        if os.name == "nt":
            import ctypes
            with patch.object(ctypes.windll.kernel32, "GetDriveTypeW", return_value=4):
                expect(cli("inspect", service, "--title", title)[0] == 2, "mapped network drive")
    for options in (("--build", 732, "--title", title), ("--title", title, "--larp", folder),
                    ("--larp", folder, "--build", 732)):
        with contextlib.redirect_stderr(io.StringIO()):
            try:
                cli("inspect", service, *options)
                raise AssertionError("ambiguous selection accepted")
            except SystemExit as exc:
                expect(exc.code == 2, "expected a command-line error")


def check_runner_selection(service, mixed):
    def variants(first, second, *options):
        manifests = [{"id": "Demo", "capabilities": first}, {"id": "demo", "capabilities": second}]
        with patch.object(checker, "object_file", side_effect=manifests):
            return cli("inspect", service, mixed, *options)

    rc, report = variants(["host.larp"], ["host.vodka"])
    expect(rc == 1 and "runner" not in report and report["rejected"] == 2, report)
    expect(all("duplicate plugin ID" in row["reason"] for row in report["results"]), report)
    for runner in ("larp", "vodka", "darner", "victory"):
        other = "host.larp" if runner != "larp" else "host.victory"
        selected = ["host.integrated", "HOST." + runner.upper()]
        for order in (0, 1):
            caps = ([other], selected) if order else (selected, [other])
            rc, report = variants(*caps, "--runner", runner)
            expect(rc == 1 and report["runner"] == runner and report["rejected"] == 1, report)
            expect(report["results"][order]["status"] == "candidate", report)
            expect(other in report["results"][1 - order]["reason"], report)
        rc, report = variants(["host.integrated"], selected, "--runner", runner)
        expect(rc == 1 and all("duplicate plugin ID" in r["reason"] for r in report["results"]), report)
    for capability in ("host.portable", "host.vise", "host.darner"):
        rc, report = variants(["host.larp", capability], ["host.future", "natives"], "--runner", "larp")
        expect(rc == 1 and capability in report["results"][0]["reason"], report)
        candidate = report["results"][1]
        expect(candidate["status"] == "candidate" and "host must resolve capabilities" in candidate["notes"], report)


def run(service, guest, mixed):
    code, report = cli("inspect", service, guest, mixed)
    a, b, c = report["results"]
    expect(code == 1 and report["rejected"] == 1, report)
    expect(a["architecture"] == "x64" and a["interface"] == "shvi", a)
    expect("vise_plugin_init" in b["exports"] and "api=vise" in b["reason"], b)
    expect(c["interface"] == "shvi" and "scriptRegister" in c["direct_imports"], c)

    # Simulate different manifests and malformed bytes entirely in memory.
    original = checker.read
    def scan(path, blob=None, manifest=None):
        def fake(file, limit):
            if file.suffix == ".json" and manifest is not None:
                return manifest
            if file == path and blob is not None:
                return blob
            return original(file, limit)
        with patch.object(checker, "read", fake):
            return checker.inspect([path])[0]

    expect(scan(guest, manifest=b'{"api":"vise"}')["interface"] == "vise", "VISE opt-in")
    expect(scan(service, manifest=b'{"gameBuilds":[1794606036,732]}')["status"] == "candidate", "host list")
    for bad in (b'{"gameBuilds":[]}', b'{"gameBuilds":[1794606036,1794606036]}',
                b'{"gameBuild":732,"gameBuilds":[1794606036]}', b'{"gameBuilds":[true,1794606036]}'):
        expect(scan(service, manifest=bad)["status"] == "rejected", bad)
    def archive(files):
        stream = io.BytesIO()
        with ZipFile(stream, "w") as z:
            for name, data in files.items():
                z.writestr(name, data)
        return survey.package("demo.zip", stream.getvalue())
    guests = archive({r"plugins\First.asi": guest.read_bytes(), "plugins/first.shvi.json": '{"api":"vise"}',
                      "plugins/Second.asi": guest.read_bytes(), "Extra.asi": service.read_bytes()})
    expect([r["status"] for r in guests] == ["candidate", "candidate", "vise_opt_in_required"], guests)
    for invalid in ({"../demo.asi": b"data"}, {"test.asi": b"x", "TEST.asi": b"y"},
                    {"demo.asi": b"x", "demo.shvi.json": "a" * 65537}):
        try:
            archive(invalid)
            raise AssertionError("unsafe ZIP accepted")
        except ValueError:
            pass
    header = bytearray(512)
    struct.pack_into("<2s58xI", header, 0, b"MZ", 64)
    struct.pack_into("<4sHHI8xHHH", header, 64, b"PE\0\0", 0x8664, 1, 1794606036, 240, 2, 0x20B)
    struct.pack_into("<II", header, 144, 184995840, len(header))
    def identity(blob):
        with patch.object(checker, "info", return_value=service.stat()), \
             patch.object(Path, "open", return_value=io.BytesIO(blob)):
            return checker.profile(service)["matched"]
    expect(identity(header), "supported profile")
    check_title_selection(service, header)
    check_runner_selection(service, mixed)
    for offset in (68, 72, 144):
        other = bytearray(header)
        other[offset] ^= 1
        expect(not identity(other), "unknown profile")
    for manifest in (b'{"id":"bad id"}', b'{"id":"a","id":"b"}', b'{"minAbi":"99.1"}',
                     b'{"api":{}}', b'{"gameBuild":true}', b'{"enabled":false}', b'[1]'):
        expect(scan(service, manifest=manifest)["status"] == "rejected", manifest)
    with patch.object(checker, "object_file", side_effect=[{"id": "Test"}, {"id": "TEST"}]):
        rows = checker.inspect([service, mixed])
    expect(all("duplicate plugin ID" in row["reason"] for row in rows), rows)

    image = mixed.read_bytes()
    direct = image.replace(b"shvi_plugin_load", b"other_plugin_000")
    expect(scan(mixed, direct)["interface"] == "direct", "registration-only import")
    legacy = image.replace(b"ScriptHookVI.dll", b"ScriptHookV.dll\0")
    expect("GTA V" in scan(mixed, legacy)["reason"], "GTA V import")
    missing = image.replace(b"scriptRegister", b"other_register")
    expect("unknown" in scan(mixed, missing)["reason"], "unknown direct import")
    pe = int.from_bytes(image[60:64], "little")
    other = image[:pe + 4] + b"\x4c\x01" + image[pe + 6:]
    expect(scan(mixed, other)["architecture"] == "x86", "wrong architecture")
    for data in (b"", b"bad", b"MZ", image[:64], image[:pe + 44], image[:len(image) // 2]):
        expect(scan(mixed, data)["status"] == "rejected", "invalid PE")

    rc, result = cli("native", "get_game_timer", "--limit", "1")
    first = result["results"][0]
    expect(rc == 0 and first["name"] == "GET_GAME_TIMER" and "rva" not in first, first)
    rc, by_id = cli("native", first["id"])
    expect(rc == 0 and by_id["results"] == [first], by_id)
    rc, denied = cli("native", "VI_CRASH_NOW_INT")
    expect(rc == 0 and denied["results"][0]["deny"] is True, denied)
    expect(cli("native", "NO_SUCH_NAME_FOR_THIS_CHECKER")[0] == 1, "no matches")
    expect(cli("native", "0xZZ")[0] == 2, "bad ID")
    with patch.object(checker, "object_file", return_value={"natives": {"a": first, "b": first}}):
        rc, err = cli("native", "a")
        expect(rc == 2 and "duplicate" in err["error"], err)
    print("SDK checker passed: three PE fixtures, title and runner selection, manifests, malformed input and native queries")


if __name__ == "__main__":
    base = ROOT / "build/test/tests"
    args = list(map(Path, sys.argv[1:])) or [
        base / "service_fixture.asi", base / "guest_fixture.asi",
        base / "dual/Release/ScriptHookVI/plugins/mixed.asi"]
    if len(args) != 3:
        raise SystemExit("usage: check_sdk.py [service.asi guest.asi mixed.asi]")
    run(*args)
