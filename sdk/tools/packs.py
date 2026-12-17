"""Preflight SHVI packs and compile DUET schema 1 data into a fresh offline staging tree."""
from __future__ import annotations

import argparse
from collections import defaultdict
from dataclasses import dataclass
from graphlib import TopologicalSorter, CycleError
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import stat
import sys

MIB = 1024 * 1024
BUILD = 1794606036
BLOCKED = set("asi dll exe com sys scr msi lnk ps1 bat cmd py lua js vbs url".split())
RESERVED = re.compile(r"(?:con|prn|aux|nul|conin\$|conout\$|(?:com|lpt)[0-9\u00b9\u00b2\u00b3])", re.I)
VERSION = re.compile(r"(?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*)){2}")
NAME = re.compile(r"[a-z0-9][a-z0-9_.-]*(?<!\.)")


def require(ok, message):
    if not ok:
        raise ValueError(message)


def integer(value, low=0, high=2**63 - 1):
    return type(value) is int and low <= value <= high


def digest(value):
    require(isinstance(value, str) and re.fullmatch("[0-9a-fA-F]{64}", value), "invalid SHA-256")
    return value.lower()


def unique(pairs):
    obj = {}
    for key, value in pairs:
        require(key not in obj, f"duplicate field {key!r}")
        obj[key] = value
    return obj


def json_object(raw):
    obj = json.loads(raw.decode("utf-8-sig"), object_pairs_hook=unique, parse_constant=invalid_number)
    require(isinstance(obj, dict), "expected a JSON object")
    return obj


def invalid_number(value):
    raise ValueError("non-finite number")


def encode(obj):
    return (json.dumps(obj, sort_keys=True, ensure_ascii=False, separators=(",", ":"),
                       allow_nan=False) + "\n").encode("utf-8")


def component(part):
    require(part and part[0] != " " and part[-1] not in " ." and
            len(part.encode("utf-16-le")) <= 510 and
            not re.search(r'[\x00-\x1f/\\:*?"<>|]', part) and
            not RESERVED.fullmatch(part.split(".")[0].rstrip(" ")), f"unsafe path part {part!r}")


def relative(value):
    require(isinstance(value, str) and len(value.encode("utf-16-le")) <= 2048 and
            value.count("/") < 16, "invalid data path")
    for part in value.split("/"):
        component(part)
    filename = value.rsplit("/", 1)[-1]
    require("." not in filename or filename.rsplit(".", 1)[-1].lower() not in BLOCKED,
            "program or script suffix refused")
    return value


def local(path):
    raw = Path(path)
    require(".." not in raw.parts, "parent traversal refused")
    result = Path(os.path.abspath(raw))
    if os.name == "nt":
        require(re.fullmatch(r"[A-Za-z]:", result.drive), "expected a local drive path")
    for part in result.parts[1:]:
        component(part)
    return result


def info(path, directory):
    attrs = path.lstat()
    refused = stat.FILE_ATTRIBUTE_REPARSE_POINT | stat.FILE_ATTRIBUTE_OFFLINE | stat.FILE_ATTRIBUTE_DEVICE
    require(not getattr(attrs, "st_file_attributes", 0) & refused and
            (stat.S_ISDIR(attrs.st_mode) if directory else
             stat.S_ISREG(attrs.st_mode) and attrs.st_nlink == 1), f"unsafe entry or link {path}")
    return attrs


def directory(path):
    for parent in reversed(path.parents):
        info(parent, True)
    info(path, True)
    return path


def transfer(path, *, limit=None, write=None):
    """Hash a plain local file. Only retain bytes for bounded text inputs."""
    directory(path.parent)
    start = info(path, False)
    require(limit is None or 0 < start.st_size <= limit, f"empty or oversized {path.name}")
    total, hasher, buf = 0, sha256(), bytearray()
    with path.open("rb") as handle:
        actual = os.fstat(handle.fileno())
        require(os.path.samestat(start, actual) and actual.st_nlink == 1, "file identity changed")
        while chunk := handle.read(MIB):
            total += len(chunk)
            require(total <= start.st_size, "file grew")
            hasher.update(chunk)
            if limit is not None:
                buf.extend(chunk)
            if write is not None:
                write(chunk)
        end = os.fstat(handle.fileno())
        require(total == start.st_size == end.st_size and start.st_mtime_ns == end.st_mtime_ns and
                end.st_nlink == 1 and os.path.samestat(end, info(path, False)), "file changed")
    return bytes(buf), hasher.hexdigest(), total


def read(path, limit=MIB):
    return transfer(path, limit=limit)[0]


@dataclass
class Entry:
    source: Path | bytes
    sha: str
    size: int

    @classmethod
    def file(cls, path):
        _, sha, size = transfer(path)
        return cls(path, sha, size)

    @classmethod
    def text(cls, data):
        return cls(data, sha256(data).hexdigest(), len(data))

    def save(self, destination):
        directory(destination.parent)
        with destination.open("xb") as handle:
            if isinstance(self.source, bytes):
                handle.write(self.source)
            else:
                _, sha, size = transfer(self.source, write=handle.write)
                require((sha, size) == (self.sha, self.size), f"changed source {self.source}")


def identifier(name):
    return isinstance(name, str) and len(name) <= 63 and NAME.fullmatch(name)


def version(value):
    return isinstance(value, str) and len(value) <= 31 and VERSION.fullmatch(value)


def manifest(obj, folder, build):
    allowed = {"format", "id", "version", "enabled", "priority", "game_build", "requires", "files"}
    require(not obj.keys() - allowed and integer(obj.get("format"), 1, 1), "invalid format or field")
    require(identifier(folder) and obj.get("id") == folder, "invalid or mismatched pack ID")
    require(version(obj.get("version")), "invalid version")
    require(type(obj.get("enabled", True)) is bool, "invalid enabled flag")
    require(integer(obj.get("priority", 0), -(2**31), 2**31 - 1), "invalid priority")
    require(integer(obj.get("game_build", 1), 1, 2**32 - 1), "invalid game_build")
    req = obj.get("requires", {})
    require(isinstance(req, dict) and len(req) <= 64 and
            all(identifier(k) and (v == "*" or version(v)) for k, v in req.items()), "invalid requires")
    files = obj.get("files")
    require(isinstance(files, dict) and len(files) <= 256, "invalid files or more than 256 keys")
    if not obj.get("enabled", True):
        return False
    require(obj.get("game_build", build) == build, "game build mismatch")
    for key, filename in files.items():
        require(len(key) <= 191 and all(NAME.fullmatch(p) for p in key.split("/")), f"bad key {key!r}")
        relative(filename)
    return True


def title_requirements(folder, baseline):
    """Inspect declarations only. Never open title assets, patches or a game process."""
    obj = json_object(read(folder / "overlay" / "manifest.json"))
    items = obj.get("files")
    require(obj.get("format") == "duet.titleview.v1" and isinstance(items, list)
            and 1 <= len(items) <= 256, "invalid title overlay")
    result = {}
    for row in items:
        require(isinstance(row, dict), "invalid title entry")
        name = relative(row.get("path")).lower()
        require(name not in result, "duplicate title path")
        relative(row.get("delta"))
        for kind in ("source", "target", "delta"):
            require(integer(row.get(kind + "Size")), f"bad {kind} size")
            digest(row.get(kind + "Sha256"))
        ops = row.get("ops")
        require(isinstance(ops, list) and 1 <= len(ops) <= 16384, "invalid title operations")
        total = 0
        for op in ops:
            require(isinstance(op, list) and len(op) == 3 and op[0] in ("add", "copy")
                    and integer(op[1]) and integer(op[2], 1), "invalid title operation")
            bound = row["deltaSize" if op[0] == "add" else "sourceSize"]
            require(op[1] + op[2] <= bound, "title operation out of bounds")
            total += op[2]
        require(total == row["targetSize"], "title size mismatch")
        source = digest(row["sourceSha256"])
        if baseline is not None:
            require(baseline.get(name) == source, f"title baseline mismatch or absent: {name}")
        result[name] = {"source": source, "target": digest(row["targetSha256"])}
    return result


def duet_inventory(root, files, prefix=""):
    found = set()
    for item in directory(root).iterdir():
        name = prefix + item.name.lower()
        if name in files:
            info(item, False)
            found.add(name)
        else:
            require(any(f.startswith(name + "/") for f in files), f"undeclared content {name}")
            found.update(duet_inventory(item, files, name + "/"))
    return found


def duet(folder, build, metadata, baseline, claims):
    raw = read(folder / "manifest.json")
    obj = json_object(raw)
    pack_id, kind = obj.get("id"), obj.get("type")
    require(integer(obj.get("schema"), 1, 1) and kind in ("kit", "npc", "preset"), "unknown DUET schema or type")
    require(identifier(pack_id) and version(obj.get("version")), "DUET ID or version outside SHVI format")
    component(pack_id)
    for field in ("title", "author", "sex", *(() if kind == "preset" else ("model",))):
        value = obj.get(field)
        require(isinstance(value, str) and 0 < len(value.encode()) <= 256 and
                not re.search(r"[\x00-\x1f\x7f]", value), f"invalid {field}")
    model = obj.get("model", "")
    require(isinstance(model, str) and (not model or re.fullmatch(r"(?!\.)[A-Za-z0-9_.-]{1,128}(?<!\.)", model)),
            "invalid model")
    require(obj["sex"] in ("male", "female"), "invalid sex")
    targets = obj.get("targets")
    require(isinstance(targets, list) and 1 <= len(targets) <= 2 and
            all(t in ("jason", "lucia") for t in targets) and len(set(targets)) == len(targets), "invalid targets")
    source = obj.get("files", {})
    require(isinstance(source, dict) and len(source) <= 253, "invalid files or more than 253 DUET assets")
    prefix = f"characters/{pack_id}/"
    entries = {prefix + "manifest": Entry.text(raw)}
    index = {"schema": 1, "id": pack_id, "type": kind, "assets": {}, "external_title": {}}
    if kind != "kit":
        require(not source and not obj.get("overlay"), "only kits can contain assets or overlays")
        if kind == "preset":
            body = read(folder / "preset.txt")
            body.decode("utf-8-sig")
            entries[prefix + "preset"] = Entry.text(body)
    else:
        kit = read(folder / "kit.json")
        recipe = json_object(kit)
        require(integer(recipe.get("schema"), 1, 1), "invalid recipe schema")
        actor = "jason" if obj["sex"] == "male" else "lucia"
        rig = "player_story000_01" if actor == "jason" else "player_story001_01"
        require(targets == [actor] and recipe.get("base") in (rig, "player_" + actor), "kit rig mismatch")
        entries[prefix + "kit"] = Entry.text(kit)
        overlay = obj.get("overlay")
        if overlay:
            require(isinstance(overlay, str) and identifier(overlay), "invalid title ID")
            index["title_id"] = overlay
            index["external_title"] = title_requirements(folder, baseline)
            for path, match in index["external_title"].items():
                previous = claims.setdefault(("title", path), (overlay, match))
                require(previous == (overlay, match), f"incompatible title requirement {path}")
            require(claims.setdefault("title_id", overlay) == overlay, "different DUET title IDs")
        names = index["assets"]
        for raw_name, checksum in source.items():
            name = relative(raw_name).lower()
            parts = name.split("/")
            require(len(name) <= 208 and len(parts) <= 14 and
                    all(re.fullmatch("[a-z0-9_+-]{1,128}", part) for part in parts[:-1]) and
                    re.fullmatch(r"(?:stream/[a-z0-9_+-][a-z0-9_+.-]*\.(?:zkit|zfid|zsm|zdd)|"
                                 r"platform/[a-z0-9_+./-]+\.zmt)", name)
                    and not parts[-1].startswith(".") and len(parts[-1]) <= 128 and name not in names,
                    f"invalid or repeated DUET asset {name}")
            expected = digest(checksum)
            old = claims.setdefault(("asset", name), expected)
            require(old == expected, f"conflicting DUET asset or full table {name}")
            key = prefix + "assets/" + sha256(name.encode()).hexdigest()
            names[name] = {"key": key, "sha256": expected}
            if not metadata:
                asset = Entry.file(folder / "content" / raw_name)
                require(asset.size and asset.sha == expected, f"missing or mismatched asset {name}")
                entries[key] = asset
        require("stream/" + model.lower() + ".zkit" in names, "missing model .zkit")
        if not metadata:
            require(duet_inventory(folder / "content", names) == names.keys(), "incomplete kit inventory")
    entries[prefix + "index"] = Entry.text(encode(index))
    return {"format": 1, "id": pack_id, "version": obj["version"], "game_build": build}, entries, index


def subdirectories(root):
    folders = []
    for path in directory(root).iterdir():
        attrs = path.lstat()
        require(not stat.S_ISLNK(attrs.st_mode) and
                not getattr(attrs, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT,
                f"unsafe entry or link {path}")
        if stat.S_ISDIR(attrs.st_mode):
            info(path, True)
            folders.append(path)
            require(len(folders) <= 2048, "more than 2048 packs")
    require(folders, "no pack directories")
    return sorted(folders)


def new_manifest(obj, entries):
    # Flat filenames preserve key-to-byte mappings without reconstructing paths from user data.
    data = {}
    for i, key in enumerate(sorted(entries)):
        table = obj.get("files", {}).get(key, "").lower().endswith(".zmt")
        data[key] = f"data/{i:03}" + (".zmt" if table else ".bin")
    return dict(obj, files=data)


def check_index(pack_id, entries, claims):
    """Protect the original DUET paths even across separately compiled batches."""
    prefix = f"characters/{pack_id}/"
    item = entries.get(prefix + "index")
    if item is None or prefix + "manifest" not in entries:
        return
    raw = read(item.source)
    require(sha256(raw).hexdigest() == item.sha, "index changed during inspection")
    index = json_object(raw)
    require(index.get("id") == pack_id and integer(index.get("schema"), 1, 1) and
            isinstance(index.get("assets"), dict) and isinstance(index.get("external_title"), dict),
            "invalid character index")
    for path, spec in index["assets"].items():
        name = relative(path).lower()
        key = prefix + "assets/" + sha256(name.encode()).hexdigest()
        require(isinstance(spec, dict) and spec.get("key") == key and key in entries and
                digest(spec.get("sha256")) == entries[key].sha, f"character index mismatch {name}")
        require(claims.setdefault(("asset", name), entries[key].sha) == entries[key].sha,
                f"conflicting DUET asset or full table {name}")
    if index["external_title"]:
        title_id = index.get("title_id")
        require(identifier(title_id) and claims.setdefault("title_id", title_id) == title_id,
                "different DUET title IDs")
        for path, spec in index["external_title"].items():
            name = relative(path).lower()
            require(isinstance(spec, dict), "invalid title entry")
            match = (digest(spec.get("source")), digest(spec.get("target")))
            require(claims.setdefault(("title", name), match) == match,
                    f"incompatible title requirement {name}")


def inspect_catalog(args, *, collect=None):
    require(not args.metadata_only or not args.out, "metadata-only mode cannot export files")
    require(integer(args.build, 1, 2**32 - 1), "invalid game build")
    baseline = None
    if args.baseline:
        baseline = {}
        for path, checksum in json_object(read(local(args.baseline))).items():
            name = relative(path).lower()
            require(name not in baseline, "duplicate baseline path")
            baseline[name] = digest(checksum)

    report = {"game_build": args.build, "packs": [], "disabled": [], "conflicts": [],
              "metadata_only": args.metadata_only, "baseline_supplied": baseline is not None}
    claims, active, providers = {}, {}, defaultdict(list)
    manifest_bytes = offered = generated_bytes = 0
    for folder in subdirectories(local(args.root)):
        try:
            summary = {}
            if args.mode == "duet":
                obj, entries, index = duet(folder, args.build, args.metadata_only, baseline, claims)
                manifest_bytes += sum(e.size for e in entries.values() if isinstance(e.source, bytes))
                require(manifest_bytes <= 16 * MIB, "DUET metadata budget exhausted")
                assets = index["assets"]
                summary = {"type": index["type"], "declared_assets": len(assets),
                           "stream": sum(k.startswith("stream/") for k in assets),
                           "tables": sum(k.endswith(".zmt") for k in assets),
                           "external_title_files": len(index["external_title"]),
                           "assets_verified": len(assets) if not args.metadata_only else 0}
                offered += len(entries) + (len(assets) if args.metadata_only else 0)
            else:
                raw = read(folder / "pack.json", 65536)
                manifest_bytes += len(raw)
                require(manifest_bytes <= 16 * MIB, "manifest budget exhausted")
                obj = json_object(raw)
                if not manifest(obj, folder.name, args.build):
                    report["disabled"].append(folder.name)
                    continue
                offered += len(obj["files"])
                require(offered <= 32768, "catalog file budget exhausted")
                entries = {k: Entry.file(folder / path) for k, path in obj["files"].items()}
                check_index(obj["id"], entries, claims)
            require(offered <= 32768, "catalog file budget exhausted")
            name = obj["id"]
            require(name not in active, f"duplicate pack ID {name}")
            stage = new_manifest(obj, entries)
            manifest(stage, name, args.build)
            length = len(encode(stage))
            generated_bytes += length
            require(length <= 65536 and generated_bytes <= 16 * MIB, "generated manifest limit exceeded")
            active[name] = stage, entries
            key_count = len(entries) + (summary["declared_assets"] if args.metadata_only else 0)
            report["packs"].append(dict(summary, id=name, keys=key_count))
            for key, entry in entries.items():
                path = obj.get("files", {}).get(key, "")
                table = key.lower().endswith(".zmt") or path.lower().endswith(".zmt")
                providers[key].append((-obj.get("priority", 0), name, entry.sha, table))
        except (OSError, ValueError, RecursionError) as ex:
            raise ValueError(f"{folder.name}: {ex}") from ex

    graph = {}
    for name, (obj, _) in active.items():
        graph[name] = obj.get("requires", {})
        for dep, version_req in graph[name].items():
            require(dep in active, f"{name} requires missing or disabled {dep}")
            require(version_req in ("*", active[dep][0]["version"]),
                    f"{name} requires {dep} at version {version_req}")
    try:
        tuple(TopologicalSorter(graph).static_order())
    except CycleError as exc:
        raise ValueError("dependency cycle: " + " -> ".join(exc.args[1])) from exc
    for key, group in sorted(providers.items()):
        if len(group) < 2:
            continue
        group.sort()
        same_bytes = len({row[2] for row in group}) == 1
        require(same_bytes or not any(row[3] for row in group), f"conflicting full tables for {key}")
        report["conflicts"].append({"key": key, "winner": group[0][1],
                                    "providers": [row[1] for row in group], "identical": same_bytes})
    for pack_id in active:
        prefix = f"characters/{pack_id}/"
        if prefix + "index" in active[pack_id][1] and prefix + "manifest" in active[pack_id][1]:
            for key in active[pack_id][1]:
                if key.startswith(prefix):
                    require(len(providers[key]) == 1, f"ambiguous character resource {key}")
    if not args.metadata_only:
        report["resources"] = len(providers)
    if args.out:
        require(active, "nothing enabled to export")
        publish(local(args.out), local(args.root), active, report)
    if collect is not None:
        collect.update(active)
    return report


def publish(dest, source, active, report):
    require(source != dest and source not in dest.parents, "output must be outside input")
    directory(dest.parent)
    # Only this previously absent destination is created. A failed run cannot
    # overwrite an existing stage. The consumer sees packs/ only on success.
    dest.mkdir()
    temp = directory(dest) / ".pending"
    temp.mkdir()
    receipts = []
    for name, (obj, entries) in sorted(active.items()):
        folder = directory(temp) / name
        folder.mkdir()
        (directory(folder) / "data").mkdir()
        for key, filename in obj["files"].items():
            entry = entries[key]
            entry.save(folder / filename)
            receipts.append({"id": name, "key": key, "bytes": entry.size, "sha256": entry.sha})
        with (directory(folder) / "pack.json").open("xb") as handle:
            handle.write(encode(obj))
    with (directory(dest) / "report.json").open("xb") as handle:
        handle.write(encode(dict(report, entries=receipts)))
    directory(temp).rename(dest / "packs")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="mode", required=True)
    for mode, help_text in (("check", "check an SHVI packs directory"),
                            ("duet", "read DUET schema 1 character data")):
        command = commands.add_parser(mode, help=help_text)
        command.add_argument("root", help="directory containing one subdirectory per pack")
        command.add_argument("--out", help="new, absent destination outside the source tree")
        command.add_argument("--build", type=int, default=BUILD)
        command.add_argument("--json", action="store_true")
        command.set_defaults(metadata_only=False, baseline=None)
        if mode == "duet":
            command.add_argument("--metadata-only", action="store_true", help="skip binary payload reads")
            command.add_argument("--baseline", help="JSON map of title paths to expected source SHA-256")
    args = parser.parse_args(argv)
    try:
        report = inspect_catalog(args)
    except (ValueError, OSError, RecursionError) as ex:
        if args.json:
            print(json.dumps({"error": str(ex)}))
        else:
            print(f"Rejected: {ex}", file=sys.stderr)
        return 1
    if args.json:
        print(json.dumps(report, sort_keys=True))
        return 0
    for pack in report["packs"]:
        print(" ".join(f"{k}={v}" for k, v in pack.items()))
    for clash in report["conflicts"]:
        print(f"{clash['key']} -> {clash['winner']} from {', '.join(clash['providers'])}")
    print(f"{len(report['packs'])} planned, {len(report['disabled'])} disabled, "
          f"{len(report['conflicts'])} shared keys")
    if args.metadata_only:
        print("Metadata only. Content hashes were not checked.")
    if args.mode == "duet":
        print("Logical files only. External title overlays and game mounts are not provided.")
    if args.out:
        print(f"Staged {report['resources']} keys in {Path(args.out) / 'packs'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
