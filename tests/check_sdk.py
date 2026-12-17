"""Exercise the SDK checker against offline test fixtures, without loading any ASI."""
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import sys
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[1]
sys.dont_write_bytecode = True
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
    print("SDK checker passed: three PE fixtures, manifests, malformed input and native queries")


if __name__ == "__main__":
    base = ROOT / "build/test/tests"
    args = list(map(Path, sys.argv[1:])) or [
        base / "service_fixture.asi", base / "guest_fixture.asi",
        base / "dual/Release/ScriptHookVI/plugins/mixed.asi"]
    if len(args) != 3:
        raise SystemExit("usage: check_sdk.py [service.asi guest.asi mixed.asi]")
    run(*args)
