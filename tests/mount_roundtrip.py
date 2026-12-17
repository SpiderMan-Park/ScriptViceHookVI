"""Read staged bytes in a private host, optionally with two local SDK examples."""
import argparse
import ctypes as c
from hashlib import sha256
from pathlib import Path
import shutil
import sys
from tempfile import mkdtemp

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "sdk/tools"))
import mount
import packs


class Summary(c.Structure):
    _fields_ = [("generation", c.c_uint64), ("total", c.c_uint64), ("build", c.c_uint32),
                ("count", c.c_uint32), ("streams", c.c_uint32), ("external", c.c_uint32),
                ("status", c.c_int32), ("title", c.c_char * 64), ("detail", c.c_char * 160)]


class Entry(c.Structure):
    _fields_ = [("generation", c.c_uint64), ("size", c.c_uint64), ("owners", c.c_uint32),
                ("path", c.c_char * 241), ("sha", c.c_char * 65)]


def func(*args):
    return c.CFUNCTYPE(c.c_int, *args)


PREFIX = [("size", c.c_uint32), ("major", c.c_uint16), ("minor", c.c_uint16)]


class Host(c.Structure):
    _fields_ = PREFIX + [("start", func(c.c_uint32)), ("tick", func(c.c_uint32, c.c_int)),
                         ("stop", func())]


class Session(c.Structure):
    _fields_ = [(k, c.c_uint32) for k in ("size", "state", "build", "ticks", "accepted", "rejected", "natives")]
    _fields_ += [("runtime", c.c_char * 32), ("host", c.c_char * 24), ("profile", c.c_char * 64)]


class Runtime(c.Structure):
    _fields_ = PREFIX + [("session", func(c.POINTER(Session))), ("has", func(c.c_char_p))]


class Mount(c.Structure):
    _fields_ = PREFIX + [("summary", func(c.POINTER(Summary))),
                         ("entry", func(c.c_uint32, c.POINTER(Entry))),
                         ("find", func(c.c_char_p, c.POINTER(Entry))),
                         ("read", func(c.c_char_p, c.c_uint64, c.c_uint64, c.c_void_p,
                                       c.c_uint32, c.POINTER(c.c_uint32)))]


def check(value, message):
    if not value:
        raise RuntimeError(str(message))


def synthetic(stage):
    source = stage.parent / "source"
    for name, key, size in [("vehicle", "stream/car.zdd", 1281183),
                            ("map", "platform/maps/region.zmt", 351337),
                            ("npc", "common/data/cast.meta", 17)]:
        folder = source / name
        folder.mkdir(parents=True)
        data = (bytes(range(251)) * (size // 251 + 1))[:size]
        (folder / "payload.dat").write_bytes(data)
        (folder / "pack.json").write_bytes(packs.encode({
            "format": 1, "id": name, "version": "1.0.0", "files": {"vfs/" + key: "payload.dat"}
        }))
    check(mount.main(["check", str(source), "--out", str(stage)]) == 0, "stage failed")


def copy_assets(source, stage):
    # Never import plugins or another host's settings into this test process.
    receipt = packs.read(source / "receipt.json", limit=8 * packs.MIB)
    records = packs.json_object(receipt)["entries"]
    stage.mkdir()
    for row in records:
        path = mount.path_key(row["path"])
        dest = stage / "Mount" / path
        dest.parent.mkdir(parents=True, exist_ok=True)
        packs.Entry.file(source / "Mount" / path).save(dest)
    (stage / "receipt.json").write_bytes(receipt)


def run(dll, stage, against, count_expected):
    module = c.CDLL(str(dll), winmode=0x900)
    query = module.shvi_query_service
    query.argtypes = (c.c_char_p, c.c_uint32)
    query.restype = c.c_void_p
    host = Host.from_address(query(b"shvi.host", 1))
    api = Mount.from_address(query(b"shvi.mount", 1))
    runtime = Runtime.from_address(query(b"shvi.runtime", 1))
    check(api.major == 1 and api.size == c.sizeof(Mount), "wrong mount table")
    receipt = packs.json_object((stage / "receipt.json").read_bytes())
    check(host.start(receipt["game_build"]) == 0, "start failed")
    try:
        state = Session()
        check(runtime.has(b"mount") and runtime.session(state) == 0 and not state.rejected
              and state.accepted == count_expected, ("load", state.accepted, state.rejected))
        if count_expected:
            for _ in range(29):
                check(host.tick(1, 1) != 0, "premature script tick")
            for _ in range(120):
                check(host.tick(1, 1) == 0, "active tick failed")
            check(runtime.session(state) == 0 and state.ticks == 120, "tick count")
        summary = Summary()
        check(api.summary(summary) == 0 and not summary.status, (summary.status, summary.detail))
        check((summary.count, summary.streams, summary.external, summary.title.decode()) ==
              (receipt["files"], receipt["stream"], receipt["external_verified"], receipt["title_id"] or ""),
              "receipt totals differ")
        buffer = c.create_string_buffer(340019)
        total = 0
        for i, expected in enumerate(sorted(receipt["entries"], key=lambda r: r["path"])):
            entry, found = Entry(), Entry()
            check(api.entry(i, entry) == 0 and entry.path == expected["path"].encode(), i)
            check(api.find(entry.path, found) == 0 and found.generation == summary.generation and
                  found.sha == entry.sha and found.size == entry.size == expected["bytes"], entry.path)
            offset, value = 0, sha256()
            while True:
                count = c.c_uint32()
                check(api.read(entry.path, entry.generation, offset, buffer, len(buffer), count) == 0, entry.path)
                if not count.value:
                    break
                value.update(buffer.raw[:count.value])
                offset += count.value
                check(offset <= entry.size, "overread")
            check(offset == entry.size and value.hexdigest() == expected["sha256"] == entry.sha.decode(), entry.path)
            if against:
                other = packs.Entry.file(against / expected["path"])
                check(other.size == entry.size and other.sha == value.hexdigest(), "reference mismatch")
            total += offset
        check(summary.total == total == receipt["total_bytes"], "byte count")
        print("PASS: files=%d streams=%d bytes=%d title_checks=%d reference_checks=%d build=%d" %
              (summary.count, summary.streams, total, summary.external, summary.count if against else 0, summary.build))
    finally:
        check(host.stop() == 0, "stop failed")
    check(api.summary(Summary()) != 0, "catalog survived stop")
    if count_expected:
        for name in ("MountReader.asi", "VisePulse.asi"):
            check(not c.windll.kernel32.GetModuleHandleW(name), name + " remained loaded")
        print("PASS: MountReader and VisePulse, 120 active ticks and clean unload")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", type=Path)
    parser.add_argument("--stage", type=Path)
    parser.add_argument("--against", type=Path)
    parser.add_argument("--samples", type=Path, help="trusted directory with locally built SDK examples")
    args = parser.parse_args()
    root = Path(mkdtemp(dir=Path.cwd(), prefix="mount-roundtrip-"))
    dest = root / "ScriptHookVI"
    if args.stage:
        copy_assets(args.stage.resolve(), dest)
    else:
        synthetic(dest)
    plugins = dest / "plugins"
    plugins.mkdir()
    if args.samples:
        for stem in ("MountReader", "VisePulse"):
            name = stem + ".asi"
            sidecar = stem + ".shvi.json"
            data = packs.json_object(packs.read(args.samples / sidecar))
            data["capabilities"].append("host.portable")
            (plugins / sidecar).write_bytes(packs.encode(data))
            shutil.copyfile(args.samples / name, plugins / name)
    binary = root / "ScriptHookVI.dll"
    shutil.copyfile(args.dll, binary)
    run(binary, dest, args.against.resolve() if args.against else None, 2 if args.samples else 0)
