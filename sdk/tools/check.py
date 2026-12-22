"""Read-only ScriptViceHookVI ASI inspection and native metadata lookup (Python 3.10+)."""
import argparse
import json
import os
from pathlib import Path
import re
import stat
import struct
import sys


DATABASE = Path(__file__).resolve().parents[2] / "data" / "vi.json"
MIB = 1024 * 1024
REGISTER = {"scriptRegister", "scriptRegisterAdditionalThread", "keyboardHandlerRegister"}
# Named exports from exports.inc and the public table accessor.
DIRECT = REGISTER | set("""
scriptUnregister keyboardHandlerUnregister scriptWait nativeInit nativePush64 nativeCall
shviLastError shviNativeExists nativeExists shviNativeByName getGameVersion shviVersion
shviLanguage getNativeCount shviLog logLine shviMark getPluginCount shviRejectedPlugins
getPluginInfo shviModsDir shviModFolder shviGetStatus gameInView shviKeyDown blockGameInput
showNotification createTexture drawImage drawRect drawText getTextWidth worldGetAllPeds
worldGetAllVehicles worldGetAllObjects shviEntityPtr shviStaticSlot shviStaticPtr getGlobalPtr
eventSubscribe eventUnsubscribe eventEmit getHookFeature hudSubtitle hudSubtitleClear getHookVersion getHookBuild getLayerName getGameBuildName blockGameKey worldGetAll spawnVehicle spawnObject giveWeapon vehiclePlateGet vehiclePlateSet
getGameBase spawnPed shvi_get_api shvi_query_service
""".split())
ENTRY = {"shvi_plugin_load", "shvi_plugin_unload", "vise_plugin_init"}
ARCH = {0x8664: "x64", 0x14C: "x86", 0xAA64: "ARM64", 0xA641: "ARM64EC"}
BUILD = 1794606036
PROFILE = (0x8664, BUILD, 184995840)
PROFILES = (("scarlett-1.0.2.1", PROFILE),)
TITLE_IMAGE = "game_scarlett_master.exe"
RUNNERS = ("larp", "vodka", "darner", "victory")
HOST_CAPS = {"host." + name for name in (*RUNNERS, "integrated", "vise", "portable")}


class HostMismatch(ValueError):
    """A valid manifest selected a different host."""


def require(ok, message):
    if not ok:
        raise ValueError(message)


def info(path):
    attrs = path.lstat()
    require(not stat.S_ISLNK(attrs.st_mode) and
            not getattr(attrs, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT,
            "link or reparse point refused")
    return attrs


def read(path, limit):
    attrs = info(path)
    require(stat.S_ISREG(attrs.st_mode), "expected a regular file")
    require(0 < attrs.st_size <= limit, f"empty file or file larger than {limit} bytes")
    with path.open("rb") as stream:
        data = stream.read(limit + 1)
    require(len(data) == attrs.st_size, "file changed during inspection")
    return data


def unique(pairs):
    result = {}
    for key, value in pairs:
        require(key not in result, "duplicate JSON key: " + key[:128])
        result[key] = value
    return result


def object_file(path, limit):
    obj = json.loads(read(path, limit).decode("utf-8-sig"), object_pairs_hook=unique)
    require(isinstance(obj, dict), "expected a JSON object")
    return obj


def inspect_pe(data, out, entry_names=None):
    """Read only named entry exports and standard import tables. Never map an image."""
    selection = ENTRY if entry_names is None else entry_names

    def unpack(fmt, pos):
        require(0 <= pos <= len(data) - struct.calcsize("<" + fmt), "truncated PE structure")
        return struct.unpack_from("<" + fmt, data, pos)

    require(data.startswith(b"MZ"), "missing DOS signature")
    pe, = unpack("I", 60)
    require(pe >= 64 and data[pe:pe + 4] == b"PE\0\0", "invalid PE signature")
    machine, count, size, flags = unpack("HH12xHH", pe + 4)
    out["architecture"] = ARCH.get(machine, f"machine {machine:#x}")
    require(machine == 0x8664, "expected Windows x64")
    require(flags & 0x2000 and flags & 2, "expected a DLL image")
    opt = pe + 24
    require(1 <= count <= 96 and size >= 112 and unpack("H", opt)[0] == 0x20B,
            "invalid PE32+ header")
    headers, = unpack("I", opt + 60)
    directories, = unpack("I", opt + 108)
    require(112 + directories * 8 <= size and opt + size + 40 * count <= headers <= len(data),
            "invalid PE directory or header size")
    sections = []
    for i in range(count):
        virtual, rva, length, raw, flags = unpack("IIII12xI", opt + size + 40 * i + 8)
        end = rva + max(virtual, length)
        require(end <= 2**32 and rva >= headers and
                (not length or headers <= raw <= len(data) - length), "invalid PE section")
        require(all(end <= start or rva >= stop for start, stop, *_ in sections),
                "overlapping PE sections")
        sections.append((rva, end, raw, length, flags))

    def locate(rva, n=1, executable=False):
        for start, stop, raw, length, flags in sections:
            if start <= rva < stop:
                offset = rva - start
                require(offset + n <= length, "unbacked or truncated PE data")
                require(not executable or flags & 0x20000000, "entry export is not executable")
                return raw + offset, raw + length
        raise ValueError("unmapped PE table or entry")

    def string(rva):
        pos, bound = locate(rva)
        end = data.find(b"\0", pos, min(bound, pos + 1024))
        require(end > pos, "invalid or overlong PE name")
        name = data[pos:end].decode("ascii")
        require(name.isprintable(), "invalid PE name")
        return name

    def directory(index, minimum):
        if index >= directories:
            return 0, 0
        rva, length = unpack("II", opt + 112 + index * 8)
        if not rva and not length:
            return 0, 0
        require(rva and length >= minimum, "invalid PE directory")
        locate(rva, length)
        return rva, length

    exports, imported, libraries = set(), set(), set()
    base, length = directory(0, 40)
    if base:
        nfun, nname, fun, names, ords = unpack("IIIII", locate(base)[0] + 20)
        require(nfun <= 65536 and nname <= 65536, "oversized export table")
        if nname:
            fpos = locate(fun, nfun * 4)[0]
            npos = locate(names, nname * 4)[0]
            opos = locate(ords, nname * 2)[0]
            for i in range(nname):
                name = string(unpack("I", npos + i * 4)[0])
                ordinal, = unpack("H", opos + i * 2)
                require(ordinal < nfun, "bad export ordinal")
                if name in selection:
                    rva, = unpack("I", fpos + ordinal * 4)
                    require(not base <= rva < base + length, "forwarded plugin entry is unverified")
                    locate(rva, executable=True)
                    exports.add(name)

    base, length = directory(1, 20)
    if base:
        pos = locate(base)[0]
        budget = 65536
        for i in range(min(1024, length // 20)):
            row = unpack("IIIII", pos + i * 20)
            if not any(row):
                break
            lib = string(row[3]).lower().replace("/", "\\").split("\\")[-1]
            libraries.add(lib)
            lookup, end = locate(row[0] or row[4], 8)
            while True:
                require(budget and lookup + 8 <= end, "invalid or oversized import table")
                budget -= 1
                value, = unpack("Q", lookup)
                lookup += 8
                if not value:
                    break
                symbol = f"#{value & 65535}" if value >> 63 else string(value + 2)
                if lib == "scripthookvi.dll":
                    imported.add(symbol)
                    require(len(imported) <= 256, "oversized ScriptHookVI.dll import set")
        else:
            raise ValueError("unterminated or oversized import directory")
    out.update(exports=sorted(exports), direct_imports=sorted(imported),
               hook_libraries=sorted(k for k in libraries if k.startswith(("scripthook", "vise"))))
    if entry_names is not None:
        return
    if directory(13, 32)[0]:
        out["notes"].append("delay imports were not evaluated")
    require("scripthookv.dll" not in libraries, "imports ScriptHookV.dll for GTA V")
    require(not imported - DIRECT, "unknown ScriptHookVI.dll imports: " + ", ".join(sorted(imported - DIRECT)[:6]))
    mode = out["api"]
    if mode == "vise":
        require("vise_plugin_init" in exports, "api=vise requires vise_plugin_init")
        out["interface"] = "vise"
        out["notes"].append("requires an available VISE guest adapter")
    elif "shvi_plugin_load" in exports:
        out["interface"] = "shvi"
        if imported:
            out["notes"].append("also requires ScriptHookVI.dll imports")
    elif imported & REGISTER and mode == "auto":
        out["interface"] = "direct"
        out["notes"].append("registration during load cannot be verified statically")
    elif "vise_plugin_init" in exports:
        raise ValueError("VISE entry requires an explicit api=vise manifest")
    elif mode == "shvi":
        raise ValueError("api=shvi requires shvi_plugin_load")
    else:
        raise ValueError("no supported plugin entry or direct registration import")

def identifier(value):
    require(isinstance(value, str) and re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]{0,63}", value),
            "invalid manifest identifier")
    return value.lower()


def version(value, count):
    require(isinstance(value, str) and len(value) < 36, "invalid numeric version")
    parts = value.split(".")
    require(len(parts) == count and all(re.fullmatch(r"0|[1-9][0-9]{0,9}", p) and
                                       int(p) < 2**32 for p in parts), "invalid numeric version")
    return tuple(map(int, parts))


def manifest(path, out, build=BUILD, runner=None):
    sidecar = path.with_suffix(".shvi.json")
    try:
        obj = object_file(sidecar, 65536)
    except FileNotFoundError:
        return
    except (ValueError, RecursionError) as exc:
        raise ValueError(f"invalid manifest: {exc}") from exc
    apply_manifest(obj, out, build, runner)


def apply_manifest(obj, out, build=BUILD, runner=None):
    require(isinstance(obj, dict), "expected a manifest object")
    fields = {"id", "version", "api", "minAbi", "gameBuild", "gameBuilds", "enabled",
              "capabilities", "dependencies", "conflicts"}
    require(obj.keys() <= fields, "unknown manifest field")
    mode = obj.get("api", "auto")
    require(mode in ("auto", "shvi", "vise"), "invalid manifest api")
    out["api"] = mode
    if "id" in obj:
        out["id"] = identifier(obj["id"])
    if "version" in obj:
        version(obj["version"], 3)
    conflicts, hosts = set(), set()
    for field in ("capabilities", "conflicts", "dependencies"):
        items = obj.get(field, {} if field == "dependencies" else [])
        require(isinstance(items, dict if field == "dependencies" else list) and len(items) <= 128,
                "invalid " + field)
        ids = {identifier(key) for key in items}
        require(len(ids) == len(items), "duplicates in " + field)
        if field == "capabilities" and runner is not None:
            hosts = ids & HOST_CAPS
            if hosts == ids:
                continue
        if field == "conflicts":
            require(out["id"] not in ids, "plugin conflicts with itself")
            conflicts = ids
        if field == "dependencies":
            require(not ids & conflicts, "dependency also listed as conflict")
            require(out["id"] not in ids, "plugin depends on itself")
            for minimum in items.values():
                if minimum != "*":
                    version(minimum, 3)
        if items:
            out["notes"].append("host must resolve " + field)
    if "minAbi" in obj:
        major, minor = version(obj["minAbi"], 2)
        require(major == 1 and minor <= 18, "incompatible minAbi for SDK ABI 1.18")
    if "gameBuild" in obj or "gameBuilds" in obj:
        require(not ("gameBuild" in obj and "gameBuilds" in obj), "choose gameBuild or gameBuilds")
        keys = obj.get("gameBuilds", [obj.get("gameBuild")])
        require(isinstance(keys, list) and 1 <= len(keys) <= 32 and
                all(type(k) is int and 0 < k < 2**32 for k in keys) and len(set(keys)) == len(keys),
                "invalid gameBuild or gameBuilds")
        out["builds"] = keys
        require(build in keys, f"no variant for game build {build}")
    require(type(obj.get("enabled", True)) is bool, "enabled must be a boolean")
    require(obj.get("enabled", True), "disabled by manifest")
    if runner is not None:
        missing = hosts - {"host.integrated", "host." + runner}
        if missing:
            raise HostMismatch("missing host capability: " + min(missing))


def inspect(paths, build=BUILD, runner=None):
    """Inspect one plugin set. A directory contributes its immediate ASI files only."""
    require(runner is None or runner in RUNNERS, "invalid runner")
    results, ids = [], {}
    def check(path):
        key = path.stem.lower()
        if not re.fullmatch(r"[a-z0-9][a-z0-9._-]{0,63}", key):
            key = "@" + key
        row = {"path": str(path), "id": key, "api": "auto",
               "status": "candidate", "notes": []}
        results.append(row)
        try:
            require(path.suffix.lower() == ".asi", "expected an .asi file")
            manifest(path, row, build, runner)
            ids.setdefault(row["id"], []).append(row)
            inspect_pe(read(path, 128 * MIB), row)
        except (ValueError, OSError, RecursionError) as exc:
            row.update(status="rejected", reason=str(exc)[:512])

    for path in paths:
        try:
            if stat.S_ISDIR(info(path).st_mode):
                files = []
                for file in path.iterdir():
                    if file.suffix.lower() == ".asi":
                        files.append(file)
                        require(len(files) <= 4096, "more than 4096 ASI entries")
                require(files, "no ASI files in directory")
                for file in sorted(files, key=lambda p: p.name.lower()):
                    check(file)
            else:
                check(path)
        except (OSError, ValueError) as exc:
            results.append({"path": str(path), "status": "rejected", "reason": str(exc)[:512]})
    for key, group in ids.items():
        if len(group) > 1:
            for row in group:
                previous = row.get("reason")
                row.update(status="rejected", reason=f"duplicate plugin ID: {key}" +
                           (f" ({previous})" if previous else ""))
    return results


def local_title_file(path):
    """Check the route to a title or config file before opening it."""
    require(".." not in path.parts, "parent traversal refused")
    if os.name == "nt":
        require(not path.anchor or (path.is_absolute() and re.fullmatch(r"[A-Za-z]:", path.drive)),
                "expected a local drive path")
    path = path.absolute()
    if os.name == "nt":
        import ctypes
        require(re.fullmatch(r"[A-Za-z]:", path.drive) and
                ctypes.windll.kernel32.GetDriveTypeW(path.anchor) in (2, 3, 6),
                "expected a local disk")
    else:
        require(path.anchor == "/", "network path refused")
    for part in path.parts[1:]:
        require(part[-1] not in " ." and not re.search(r'[\x00-\x1f\\:*?"<>|]', part)
                and not re.fullmatch(r"con|prn|aux|nul|conin\$|conout\$|(?:com|lpt)[0-9\u00b9\u00b2\u00b3]",
                                     part.split(".")[0].rstrip(" "), re.I),
                "unsafe title path component")
    unsafe = stat.FILE_ATTRIBUTE_DEVICE | stat.FILE_ATTRIBUTE_OFFLINE
    for parent in reversed(path.parents):
        attrs = info(parent)
        require(stat.S_ISDIR(attrs.st_mode) and not getattr(attrs, "st_file_attributes", 0) & unsafe,
                "invalid title directory")
    attrs = info(path)
    require(stat.S_ISREG(attrs.st_mode) and not getattr(attrs, "st_file_attributes", 0) & unsafe,
            "expected a regular local file")
    return path


def selected_title(title, larp):
    if larp is not None:
        config = local_title_file(larp / "game-dir.txt")
        require(info(config).st_nlink == 1, "linked game-dir.txt refused")
        raw = read(config, 65536).decode("utf-8-sig")
        line = re.fullmatch(r"([^\r\n]+)(?:\r?\n)?", raw)
        require(line, "expected one directory in game-dir.txt")
        folder = Path(line[1])
        require(folder.is_absolute(), "game-dir.txt must name an absolute local directory")
        title = folder / TITLE_IMAGE
    require(title.suffix.lower() == ".exe", "expected a title .exe")
    return profile(local_title_file(title))


def profile(path):
    """Match the three compiled identity fields without loading a title."""
    attrs = info(path)
    require(stat.S_ISREG(attrs.st_mode), "expected a regular title file")
    with path.open("rb") as stream:
        header = stream.read(64)
        require(len(header) == 64 and header[:2] == b"MZ", "invalid DOS header")
        offset, = struct.unpack_from("<I", header, 60)
        require(64 <= offset <= min(4 * MIB, attrs.st_size - 88), "invalid PE header offset")
        stream.seek(offset)
        nt = stream.read(88)
    require(len(nt) == 88 and nt[:4] == b"PE\0\0", "invalid NT header")
    machine, sections, build = struct.unpack_from("<HHI", nt, 4)
    optional, flags, magic = struct.unpack_from("<HHH", nt, 20)
    size, headers = struct.unpack_from("<II", nt, 80)
    require(1 <= sections <= 96 and magic == 0x20B and optional >= 112 and
            flags & 2 and not flags & 0x2000 and size and
            offset + 24 + optional + sections * 40 <= headers <= min(size, attrs.st_size),
            "unexpected title header")
    matches = [name for name, fields in PROFILES if fields == (machine, build, size)]
    match = len(matches) == 1
    return {"architecture": ARCH.get(machine, hex(machine)), "gameBuild": build,
            "imageBytes": size, "profile": matches[0] if match else None,
            "matched": match, "scope": "header only"}


def print_profile(title):
    print(f"{title['profile'] or 'unsupported'} | {title['architecture']} | "
          f"build {title['gameBuild']} | {title['imageBytes']} bytes | header only")


def inspection(args):
    build = args.build
    require(0 < build < 2**32, "invalid build key")
    result = {"results": [], "rejected": 0}
    runner = args.runner
    if args.larp is not None:
        require(runner in (None, "larp"), "--larp requires the larp runner")
        runner = "larp"
    if runner is not None:
        result["runner"] = runner
    if args.title is not None or args.larp is not None:
        title = result["title"] = selected_title(args.title, args.larp)
        if not title["matched"]:
            result["error"] = "Unknown or ambiguous title profile. No plugins inspected."
            return result, 1
        build = title["gameBuild"]
    rows = inspect(args.paths, build, runner)
    result.update(results=rows, rejected=sum(r["status"] == "rejected" for r in rows))
    return result, int(result["rejected"] > 0)


def native(path, query, limit):
    table = object_file(path, 32 * MIB).get("natives")
    require(isinstance(table, dict) and 0 < len(table) <= 100000, "invalid native table")
    key = query.strip().upper()
    require(0 < len(key) <= 256 and 1 <= limit <= 1000, "invalid query or limit (1..1000)")
    if key.startswith("0X"):
        require(re.fullmatch(r"0X[0-9A-F]{1,16}", key), "invalid native ID")
        key = f"0X{int(key, 16):016X}"
    names, ids, matches = set(), set(), []
    for name, entry in table.items():
        require(re.fullmatch(r"[a-zA-Z_0-9]{1,256}", name) and isinstance(entry, dict),
                "invalid native entry")
        nid = entry.get("id")
        require(isinstance(nid, str) and re.fullmatch(r"0x[0-9a-fA-F]{1,16}", nid),
                "invalid native ID in " + name)
        number = int(nid, 16)
        require(number not in ids and name.upper() not in names, "duplicate native ID or name")
        names.add(name.upper())
        ids.add(number)
        args, params, ret = entry.get("args"), entry.get("params"), entry.get("ret")
        require(type(args) is int and 0 <= args <= 256 and isinstance(params, list) and
                len(params) <= 256 and (ret is None or isinstance(ret, str)) and
                type(entry.get("deny", False)) is bool and
                all(isinstance(x, str) and len(x) <= 256 and x.isprintable()
                    for x in [*params, entry.get("namespace"), entry.get("confidence"), ret or ""]),
                "invalid native metadata in " + name)
        if key in name.upper() or key == f"0X{number:016X}":
            matches.append({"name": name, "id": nid, "args": args, "params": params, "ret": ret,
                            "namespace": entry["namespace"], "confidence": entry["confidence"],
                            "deny": entry.get("deny", False)})
    matches.sort(key=lambda x: (x["name"].upper() != key, x["name"]))
    return {"total": len(matches), "results": matches[:limit]}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    scan = commands.add_parser("inspect", help="inspect ASI files and immediate directory contents")
    scan.add_argument("paths", type=Path, nargs="+")
    scan.add_argument("--runner", choices=RUNNERS, help="check manifest host requirements for this runner")
    source = scan.add_mutually_exclusive_group()
    source.add_argument("--build", type=int, default=BUILD, help="check plugin selection for a host key")
    source.add_argument("--title", type=Path, help="select a known build from a local title EXE header")
    source.add_argument("--larp", type=Path, help="read game-dir.txt in a local Larp root to identify the title")
    identity = commands.add_parser("profile", help="match title header metadata without running the file")
    identity.add_argument("file", type=Path)
    lookup = commands.add_parser("native", help="search a name fragment or exact 0x ID")
    lookup.add_argument("query")
    lookup.add_argument("--db", type=Path, default=DATABASE)
    lookup.add_argument("--limit", type=int, default=20)
    for command in (scan, lookup, identity):
        command.add_argument("--json", action="store_true", help="emit machine-readable JSON")
    args = parser.parse_args(argv)
    try:
        if args.command == "inspect":
            result, code = inspection(args)
        elif args.command == "profile":
            result = profile(args.file)
            code = int(not result["matched"])
        else:
            result = native(args.db, args.query, args.limit)
            code = int(result["total"] == 0)
    except (ValueError, OSError, RecursionError) as exc:
        message = str(exc)[:512]
        print(json.dumps({"error": message}) if args.json else "Error: " + message)
        return 2
    if args.json:
        print(json.dumps(result, indent=2))
    elif args.command == "profile":
        print_profile(result)
    elif args.command == "inspect":
        if "runner" in result:
            print(f"Selected runner: {result['runner']}")
        if "title" in result:
            print_profile(result["title"])
            if "error" in result:
                print(result["error"])
                return code
        for row in result["results"]:
            detail = row.get("reason", row.get("interface", "unknown"))
            print(f"{row['status']} | {row['path']} | {row.get('architecture', '?')} | {detail}")
            for note in row.get("notes", []):
                print("  " + note)
        print("Static candidates only. Runtime compatibility and trust are unverified.")
    else:
        for row in result["results"]:
            status = "DENIED" if row["deny"] else "listed"
            print(f"{row['namespace']}.{row['name']} | {row['id']} | {row['args']} slots | "
                  f"{row['confidence']} | {status}")
        print(f"Showing {len(result['results'])} of {result['total']} matches.")
    return code


if __name__ == "__main__":
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(errors="backslashreplace")
    raise SystemExit(main())
