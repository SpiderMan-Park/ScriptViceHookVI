"""Read loose directories through the exact release DLL. Never launch a title."""
import argparse
import ctypes as c
from hashlib import sha256
from pathlib import Path
import shutil
import struct
import subprocess
from tempfile import mkdtemp
import time

from mount_roundtrip import PREFIX, Entry, Host, Mount, Summary, check, func

BUILD = 1794606036
TABLE = "platform/data/test/display.zmt"


class GameInfo(c.Structure):
    _fields_ = [("size", c.c_uint32), ("state", c.c_uint32), ("rest", c.c_char * 248)]


class Game(c.Structure):
    _fields_ = PREFIX + [("summary", func(c.POINTER(GameInfo)))]


def write(path, data):
    if len(str(path)) >= 255:
        path = Path("\\\\?\\" + str(path))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def asset(ext, seed=b"fixture"):
    types = {"zkit": 0x1F03, "zdd": 0x1FB1, "zsm": 0x1F6A, "zfid": 0x1F0B}
    head = b"PSIN" + struct.pack(">I", 16) if ext == "zmt" else b"RSC8" + struct.pack("<I", types[ext])
    return head + b"\0" * 24 + seed


class Loose:
    def __init__(self, args):
        self.args = args
        self.root = Path(mkdtemp(dir=args.scratch.resolve(), prefix="m"))
        self.stage = self.root / "ScriptHookVI"
        self.assets = self.stage / "assets"
        self.assets.mkdir(parents=True)
        self.dll = self.root / "ScriptHookVI.dll"
        shutil.copyfile(args.dll, self.dll)
        self.digest = sha256(self.dll.read_bytes()).hexdigest()
        print("DLL SHA256", self.digest, "fixture", self.root, flush=True)
        self.module = c.CDLL(str(self.dll), winmode=0x900)
        query = self.module.shvi_query_service
        query.argtypes = (c.c_char_p, c.c_uint32)
        query.restype = c.c_void_p
        self.host = Host.from_address(query(b"shvi.host", 1))
        self.api = Mount.from_address(query(b"shvi.mount", 1))
        self.game = Game.from_address(query(b"shvi.game_mount", 1))
        check(not query(b"shvi.character_packs", 1), "unexpected editor contract")
        self.gen = 0
        self.expected = {}
        self.owners = {}

    def install(self, name, files, accepted=True):
        for key, payload in files.items():
            write(self.assets / name / key, payload)
            if accepted:
                path = key.lower()
                value = sha256(payload).hexdigest()
                check(self.expected.setdefault(path, value) == value, path)
                self.owners[path] = self.owners.get(path, 0) + 1

    def inspect(self, label, build=BUILD, during=None, route=True):
        now = time.perf_counter()
        check(self.host.start(build) == 0, "host startup")
        ms = round((time.perf_counter()-now)*1000)
        try:
            info = GameInfo()
            check(self.game.summary(info) == 0 and not info.state, "game evidence in offline host")
            s = Summary()
            check(self.api.summary(s) == 0 and s.generation > self.gen, "session reuse")
            self.gen = s.generation
            print(label, "scan_ms", ms, "status", s.status, "files", s.count, "streams", s.streams,
                  "bytes", s.total, "title_checks", s.external, flush=True)
            check(not s.title and not s.external, "unexpected title dependency")
            status = -126 if build != BUILD else 0 if self.expected else -120
            check(s.status == status and s.count == len(self.expected), (s.detail, len(self.expected)))
            check(s.streams == sum(k.startswith("stream/") for k in self.expected), "stream count")
            check(self.api.entry(s.count, Entry()) != 0, "unexpected resource")
            seen, total = [], 0
            for i in range(s.count):
                e = Entry()
                check(self.api.entry(i, e) == 0 and e.generation == s.generation, "entry")
                key = e.path.decode()
                seen.append(key)
                check(e.owners == self.owners[key] and e.sha.decode() == self.expected[key], key)
                data, count, digest, offset = c.create_string_buffer(333331), c.c_uint32(), sha256(), 0
                check(self.api.read(e.path, self.gen-1, 0, data, 12, count) != 0 and not count.value, "stale read")
                while offset < e.size:
                    check(self.api.read(e.path, self.gen, offset, data, len(data), count) == 0 and count.value, key)
                    digest.update(data.raw[:count.value])
                    offset += count.value
                check(offset == e.size and digest.hexdigest() == self.expected[key], ("changed bytes", key))
                total += offset
            check(seen == sorted(self.expected) and total == s.total, "incomplete resource isolation")
            if during:
                during()
                check(self.api.entry(s.count, Entry()) != 0, "unexpected hot addition")
        finally:
            check(self.host.stop() == 0, "shutdown")
        check(self.api.summary(Summary()) != 0, "catalog leaked")
        check(sha256(self.dll.read_bytes()).hexdigest() == self.digest, "binary changed")
        if route and self.args.router and s.count:
            subprocess.run([str(self.args.router.resolve()), str(self.stage),
                            str(s.count-s.streams), str(s.streams)], check=True)
        return s

    def real(self):
        files = {}
        for folder in ["stream", "platform"]:
            for path in (self.args.resources / folder).rglob("*"):
                if path.is_file():
                    key = path.relative_to(self.args.resources).as_posix()
                    check(path.suffix in (".zkit", ".zfid", ".zdd", ".zsm", ".zmt"), key)
                    files[key] = path.read_bytes()
        self.install("Example", files)
        check(not list(self.root.rglob("*.json")) and not list(self.root.rglob("*.on")), "companion files")
        s = self.inspect("raw files without editor")
        check(s.count == len(files), "real directory")
        table = next(k for k in files if k.startswith("platform/"))
        stream = next(k for k in files if k.startswith("stream/"))
        self.install("Second", {table: files[table], "stream/new.zdd": asset("zdd")})
        self.install("Third", {table: asset("zmt"), "stream/drop.zsm": asset("zsm")}, False)
        self.install("Wrong", {stream: files[stream], "stream/drop2.zkit": asset("zkit")}, False)
        self.install("Zero", {"stream/damaged.zdd": b"invalid"}, False)
        self.inspect("raw files plus new mod, conflicting table, duplicate stream and damaged mod")

    def artificial(self):
        self.inspect("empty")
        self.inspect("wrong build", build=1)
        self.install("Broken", {"stream/plain.zdd": b"bad"}, False)
        self.inspect("all invalid")
        self.install("First", {"stream/plain.zdd": asset("zdd", b"\xff" * 750000)})
        self.inspect("stream alone without kit")
        def add():
            try:
                with (self.assets / "First/stream/plain.zdd").open("r+b"):
                    raise RuntimeError("accepted file is writable")
            except PermissionError:
                pass
            self.install("Second/content", {TABLE: asset("zmt"), "stream/Extra.zsm": asset("zsm")})
        self.inspect("stable during play", during=add, route=False)
        with (self.assets / "First/stream/plain.zdd").open("r+b"):
            pass
        self.inspect("cold restart")
        self.install("Third", {TABLE: asset("zmt"), "stream/another.zfid": asset("zfid")})
        self.install("X", {TABLE: asset("zmt", b"different"), "stream/x.zsm": asset("zsm")}, False)
        self.install("Y", {"stream/PLAIN.zdd": asset("zdd"), "stream/y.zdd": asset("zdd")}, False)
        self.install("Z", {"stream/z.zdd": asset("zdd"), "stream/z.dll": b"ignored"}, False)
        self.install("Za", {"stream/folder/deep.zkit": asset("zkit")}, False)
        self.install("Zb", {"stream/b.zsm": asset("zdd")}, False)
        self.install("Zc", {"platform/c.zmt": b"PSIN" + b"\xff"*20}, False)
        self.install("Zd", {"stream/linked.zdd": asset("zdd")}, False)
        (self.root / "outside").hardlink_to(self.assets / "Zd/stream/linked.zdd")
        self.install("Ze", {"stream/"+"a"*150+".zdd": asset("zdd")}, False)
        self.inspect("deduplication and complete-folder isolation")
        check(not list(self.root.rglob("*.json")) and not list(self.root.rglob("*.on")), "unexpected descriptor")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", type=Path)
    parser.add_argument("--scratch", type=Path, required=True)
    parser.add_argument("--router", type=Path)
    parser.add_argument("--resources", type=Path)
    parser.add_argument("--scale", type=int)
    args = parser.parse_args()
    case = Loose(args)
    if args.resources:
        case.real()
    elif args.scale:
        for i in range(args.scale):
            case.install(str(i), {TABLE: asset("zmt"), f"stream/f{i}.zdd": asset("zdd")})
        case.inspect("many mods sharing a table")
    else:
        case.artificial()
        other = Loose(args)
        other.install("Tables", {TABLE: asset("zmt")})
        other.inspect("platform only")
    print("PASS direct resource folders, readback hashes and mock routing. No game session.")
