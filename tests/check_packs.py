"""Offline, synthetic pack preflight tests. No game files or processes are needed."""
import contextlib
from hashlib import sha256
import io
import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "sdk/tools"))
import packs
import mount
import legacy_game_mount as game_mount


def put(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(value if isinstance(value, bytes) else json.dumps(value).encode("utf-8"))


def checksum(data):
    return sha256(data).hexdigest()


def native(name, key="ui/message", **kwargs):
    obj = {"format": 1, "id": name, "version": "1.0.0", "files": {key: "hello.txt"}}
    obj.update(kwargs)
    return obj


def character(name, kind):
    return {"schema": 1, "id": name, "title": name, "type": kind, "author": "test",
            "version": "1.2.3", "sex": "female", "model": name, "targets": ["lucia"]}


class Packs(unittest.TestCase):
    def setUp(self):
        self.temp = TemporaryDirectory(dir=Path.cwd())
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.src, self.dest = self.root / "input", self.root / "stage"

    def run_tool(self, *options, error=None, mode="check", source=None):
        stdout = io.StringIO()
        with contextlib.redirect_stdout(stdout):
            code = packs.main([mode, str(source or self.src), *map(str, options), "--json"])
        data = json.loads(stdout.getvalue())
        self.assertEqual(code, int(error is not None), data)
        if error is not None:
            self.assertIn(error, data["error"])
        return data

    def loose(self, *args, mode="check", error=None, source=None):
        stream = io.StringIO()
        with contextlib.redirect_stdout(stream):
            code = mount.main([mode, str(source or self.src), *map(str, args)])
        result = json.loads(stream.getvalue())
        self.assertEqual(code, int(error is not None), result)
        if error:
            self.assertIn(error, result["error"])
        return result

    def test_loose_stage_and_compare(self):
        self.add("vehicle", key="vfs/stream/car.zdd")
        self.add("map", key="vfs/platform/maps/data.zmt")
        summary = self.loose("--out", self.dest)
        self.assertEqual(summary["files"], 2)
        self.assertTrue(summary["staged"])
        root = self.dest / "Mount"
        self.assertEqual((root / "stream/car.zdd").read_bytes(), b"vehicle")
        self.assertEqual(self.loose("--against", root)["compared"], 2)
        (root / "stream/car.zdd").write_bytes(b"other")
        self.loose("--against", root, error="digest mismatch")
        self.assertEqual((root / "stream/car.zdd").read_bytes(), b"other")

    def test_sdk_loose_example(self):
        source = ROOT / "sdk/examples/native/stage"
        report = self.loose("--out", self.dest, source=source)
        self.assertEqual(report["files"], 1)
        self.assertEqual((self.dest / "Mount/common/example/message.dat").read_bytes(),
                         (source / "demo/message.txt").read_bytes())

    def test_loose_path_policy(self):
        for rejected in ("stream/backup.zip", "platform/setup.zsh", "stream/.hidden.zdd",
                         "stream/folder/car.zdd", "common/../data.xml"):
            with self.subTest(path=rejected), self.assertRaises(ValueError):
                mount.path_key(rejected)
        self.add("unsupported", key="vfs/platform/path.rpf")
        self.loose("--out", self.dest, error="unsupported loose-file")
        self.assertFalse(self.dest.exists())

    def test_loose_collision(self):
        self.add("one", key="vfs/stream/hud.zdd")
        self.add("two", key="vfs/stream/hud.zdd", priority=25)
        self.loose("--out", self.dest, error="conflicting loose files")
        self.assertFalse(self.dest.exists())

    def test_external_title_must_match(self):
        folder = self.add_kit()
        file = folder / "overlay/manifest.json"
        doc = json.loads(file.read_bytes())
        doc["files"][0]["path"] = "data/demo.ttpf"
        put(file, doc)
        self.loose("--out", self.dest, mode="duet", error="prepared --title-view")
        view = self.root / "view"
        put(view / "data/demo.ttpf", b"wrong")
        self.loose("--out", self.dest, "--title-view", view, mode="duet", error="title digest mismatch")
        self.assertFalse(self.dest.exists())
        put(view / "data/demo.ttpf", b"hello!")
        self.assertEqual(self.loose("--out", self.dest, "--title-view", view,
                                    mode="duet")["external_verified"], 1)
        compiled = self.root / "compiled"
        self.run_tool("--out", compiled, mode="duet")
        checked = self.loose("--against", self.dest / "Mount", source=compiled / "packs")
        self.assertEqual(checked["compared"], 3)
        self.assertEqual(checked["external_required"], 1)

    def add(self, name, **options):
        folder = self.src / name
        put(folder / "pack.json", native(name, **options))
        put(folder / "hello.txt", name.encode("ascii"))
        return folder

    def add_kit(self, name="sailor", table=b"table", overlay=True, platform="platform/packs/data.zmt"):
        folder = self.src / name
        manifest = character(name, "kit")
        bodies = {f"stream/{name}.zkit": b"model", f"stream/{name}+hi.zdd": b"mesh",
                  platform: table}
        manifest["files"] = {k: checksum(v) for k, v in bodies.items()}
        for path, body in bodies.items():
            put(folder / "content" / path, body)
        if overlay:
            manifest["overlay"] = "demo-title"
            row = {"path": "data/demo.bin", "sourceSize": 5, "sourceSha256": checksum(b"hello"),
                   "targetSize": 6, "targetSha256": checksum(b"hello!"), "deltaSize": 1,
                   "deltaSha256": checksum(b"!"), "delta": "demo.delta", "ops": [["copy", 0, 5], ["add", 0, 1]]}
            put(folder / "overlay/manifest.json", {"format": "duet.titleview.v1", "files": [row]})
        put(folder / "manifest.json", manifest)
        put(folder / "kit.json", {"schema": 1, "base": "player_lucia"})
        return folder

    def test_game_mount_review(self):
        folder = self.add_kit(platform="platform/packs/base/data/metapeds.zmt")
        file = folder / "overlay/manifest.json"
        doc = json.loads(file.read_bytes())
        doc["files"][0]["path"] = "packs.rpf"
        put(file, doc)
        view = self.root / "view"
        put(view / "packs.rpf", b"hello!")
        self.loose("--out", self.dest, "--title-view", view, mode="duet")
        checksum_expected = checksum((self.dest / "receipt.json").read_bytes())
        args = self.dest, self.src, view
        checked = dict(matched=True, gameBuild=packs.BUILD)
        with patch.object(game_mount, "profile", return_value=checked):
            report = game_mount.review(*args)
            self.assertNotIn("reviewed_profile", report)
            self.assertEqual((report["platform"], report["stream"], report["live_verified"]), (1,2,False))
            self.assertEqual(game_mount.review(*args, checksum_expected)["reviewed_profile"],
                             [checksum_expected,"demo-title",1])
            with self.assertRaisesRegex(ValueError, "receipt SHA-256"):
                game_mount.review(*args, "0"*64)
            put(view / "packs.rpf", b"wrong!")
            with self.assertRaisesRegex(ValueError, "external title digest"):
                game_mount.review(*args)
            put(view / "packs.rpf", b"hello!")
            put(self.dest / "Mount/stream/sailor.zkit", b"wrong")
            with self.assertRaisesRegex(ValueError, "stage mismatch"):
                game_mount.review(*args)
        with patch.object(game_mount, "profile", return_value=dict(matched=False)):
            with self.assertRaisesRegex(ValueError, "unsupported title"):
                game_mount.review(*args)

    def test_game_mount_reject_unrelated_platform_table(self):
        folder = self.add_kit()
        file = folder / "overlay/manifest.json"
        doc = json.loads(file.read_bytes())
        doc["files"][0]["path"] = "packs.rpf"
        put(file, doc)
        view = self.root / "view"
        put(view / "packs.rpf", b"hello!")
        self.loose("--out", self.dest, "--title-view", view, mode="duet")
        with patch.object(game_mount, "profile", return_value=dict(matched=True,gameBuild=packs.BUILD)):
            with self.assertRaisesRegex(ValueError, "unsupported character path"):
                game_mount.review(self.dest,self.src,view)

    def test_native_round_trip(self):
        self.add("zulu", priority=4)
        self.add("alpha", priority=4, requires={"zulu": "1.0.0"})
        self.add("extra", priority=2)
        self.add("vehicle", key="vehicles/car/colors")
        self.add("map", key="maps/city")
        self.add("hidden", enabled=False, priority=999)
        report = self.run_tool("--out", self.dest)
        self.assertEqual(report["resources"], 3)
        self.assertEqual(report["disabled"], ["hidden"])
        self.assertEqual(report["conflicts"], [{"key": "ui/message", "winner": "alpha",
                                              "providers": ["alpha", "zulu", "extra"], "identical": False}])
        stage = self.dest / "packs"
        self.assertEqual(self.run_tool(source=stage)["conflicts"], report["conflicts"])
        self.assertEqual((stage / "alpha/data/000.bin").read_bytes(), b"alpha")
        before = (self.dest / "report.json").read_bytes()
        self.run_tool("--out", self.dest, error="stage")
        self.assertEqual((self.dest / "report.json").read_bytes(), before)
        self.run_tool("--out", self.src / "nested", error="outside")

    def test_dependency_checks(self):
        self.add("a", requires={"b": "*"})
        self.run_tool(error="missing")
        self.add("b", requires={"a": "*"})
        self.run_tool(error="cycle")
        self.add("b", enabled=False)
        self.run_tool(error="disabled")
        self.add("b", version="1.0.1")
        self.add("a", requires={"b": "1.0.0"})
        self.run_tool(error="requires b at version")
        self.add("a", game_build=777)
        self.run_tool(error="game build")
        self.run_tool("--build", 777)

    def test_native_validation(self):
        folder = self.add("one")
        for field, value in (("id", "other"), ("version", "01.0.1"), ("priority", 2**31),
                             ("enabled", 1), ("game_build", True), ("extra", "unused"),
                             ("files", {"x": "bad.Dll"}), ("files", {"x": "NUL.csv"}),
                             ("files", {"a//b": "hello.txt"}), ("files", {"x": "../outside"}),
                             ("files", {"x": "C:/file"}), ("files", {"x": "thing:stream"}),
                             ("files", {"x": "/root"}), ("files", {"x": "bad\\data.txt"}),
                             ("files", {"x": "data./hello"}), ("files", {"a": "aux /file"}),
                             ("files", {"x": "/".join(["dir"] * 17)}),
                             ("files", {str(i): "hello.txt" for i in range(257)})):
            with self.subTest(field=field, value=str(value)[:120]):
                put(folder / "pack.json", native("one", **{field: value}))
                self.run_tool("--out", self.dest, error="one")
                self.assertFalse(self.dest.exists())
        for bad in [b'{"id":"one","id":"two"}', b'{"x":NaN}', b"x" * 65537, b"\xff", b"[1]"]:
            put(folder / "pack.json", bad)
            self.run_tool(error="one")

    def test_links_refused(self):
        folder = self.add("linked")
        os.link(folder / "hello.txt", self.root / "second")
        self.run_tool(error="link")
        os.link(folder / "pack.json", self.root / "copy")
        self.run_tool(error="link")

    def test_table_priority_cannot_replace_content(self):
        for name in ["one", "two"]:
            folder = self.add(name, priority=int(name == "two"), files={"same": "meta.zmt"})
            put(folder / "meta.zmt", name.encode("ascii"))
        self.run_tool("--out", self.dest, error="full tables")
        self.assertFalse(self.dest.exists())

    def test_duet_round_trip(self):
        self.add_kit()
        put(self.src / "visitor/manifest.json", character("visitor", "npc"))
        preset = character("outfit", "preset")
        del preset["model"]
        put(self.src / "outfit/manifest.json", preset)
        put(self.src / "outfit/preset.txt", b"example-preset")
        baseline = self.root / "baseline.json"
        put(baseline, {"data/demo.bin": checksum(b"hello")})
        result = self.run_tool("--baseline", baseline, "--out", self.dest, mode="duet")
        self.assertEqual(result["resources"], 11)
        self.assertEqual(self.run_tool(source=self.dest / "packs")["resources"], 11)
        root = self.dest / "packs/sailor"
        paths = json.loads((root / "pack.json").read_text())["files"]
        index = json.loads((root / paths["characters/sailor/index"]).read_bytes())
        high = index["assets"]["stream/sailor+hi.zdd"]
        self.assertEqual((root / paths[high["key"]]).read_bytes(), b"mesh")
        self.assertEqual(high["sha256"], checksum(b"mesh"))
        self.assertEqual(index["external_title"]["data/demo.bin"]["source"], checksum(b"hello"))
        self.assertFalse(list(root.rglob("*.delta")))

    def test_metadata_does_not_read_payload(self):
        self.add_kit()
        with patch.object(packs.Entry, "file", side_effect=AssertionError("unexpected payload access")):
            result = self.run_tool("--metadata-only", mode="duet")
        self.assertEqual(result["packs"][0]["assets_verified"], 0)
        self.assertEqual(result["packs"][0]["declared_assets"], 3)
        self.run_tool("--metadata-only", "--out", self.dest, mode="duet", error="cannot export")
        self.assertFalse(self.dest.exists())

    def test_baseline_and_bounds(self):
        folder = self.add_kit()
        path = self.root / "baseline.json"
        put(path, {"data/demo.bin": checksum(b"wrong")})
        self.run_tool("--baseline", path, "--out", self.dest, mode="duet", error="baseline mismatch")
        header = folder / "overlay/manifest.json"
        data = json.loads(header.read_text())
        data["files"][0]["ops"][1][1] = 1
        put(header, data)
        self.run_tool("--out", self.dest, mode="duet", error="out of bounds")
        self.assertFalse(self.dest.exists())

    def test_duet_refuses_collision(self):
        self.add_kit("actor")
        self.add_kit("other", table=b"same path, other bytes")
        self.run_tool("--out", self.dest, mode="duet", error="full table")
        self.run_tool("--metadata-only", mode="duet", error="full table")
        self.assertFalse(self.dest.exists())

    def test_duet_identity_and_inventory(self):
        folder = self.add_kit()
        put(folder / "content/stream/sailor.zkit", b"tampered")
        self.run_tool("--out", self.dest, mode="duet", error="mismatched asset")
        put(folder / "content/stream/sailor.zkit", b"model")
        put(folder / "content/unlisted", b"extra")
        self.run_tool("--out", self.dest, mode="duet", error="undeclared content")
        self.assertFalse(self.dest.exists())

    def test_cross_batch_table_collision(self):
        self.add_kit("first")
        self.run_tool("--out", self.dest, mode="duet")
        self.src = self.root / "second"
        self.add_kit("other", table=b"incompatible")
        other = self.root / "other-stage"
        self.run_tool("--out", other, mode="duet")
        combined = self.dest / "packs"
        (other / "packs/other").rename(combined / "other")
        self.run_tool(source=combined, error="full table")

    def test_compiled_character_key_cannot_be_shadowed(self):
        self.add_kit("first")
        self.run_tool("--out", self.dest, mode="duet")
        self.src = self.dest / "packs"
        self.add("other", key="characters/first/index", priority=100)
        self.run_tool(error="ambiguous character resource")

    def test_source_change_does_not_publish(self):
        folder = self.add("example")
        original = packs.Entry.save

        def modified(entry, path):
            put(folder / "hello.txt", b"changed")
            original(entry, path)

        with patch.object(packs.Entry, "save", modified):
            self.run_tool("--out", self.dest, error="changed source")
        self.assertFalse((self.dest / "packs").exists())


if __name__ == "__main__":
    unittest.main()
