"""Read-only DUET installation check for Larp. No game or plugin code is run."""
import argparse
import configparser
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import sys

sys.dont_write_bytecode = True
from check import DATABASE, MIB, info, inspect_pe, manifest, object_file, read, require


BUILD = "1.0.2.1"
VISE_PLUGIN = {"vise_plugin_init", "vise_plugin_shutdown"}
VISE_CORE = {"vise_core_bootstrap", "vise_core_shutdown"}
DUET_CORE = {"core_host_check", "core_init", "core_tick", "core_shutdown"}
EDITORS = {"skin133.asi", "forma.asi", "lucia_mandy.asi", "modmee.asi"}
SHVI = "mods/ScriptHookVI"
LEGACY = "mods/shvi"
VISE = "bin/plugins"
ERRORS = (OSError, ValueError, RecursionError, configparser.Error)


def present(path):
    """Check all existing components before inspecting a child of a directory."""
    try:
        for parent in reversed(path.parents):
            require(stat.S_ISDIR(info(parent).st_mode), "invalid parent directory")
        info(path)
        return True
    except FileNotFoundError:
        return False


def listing(path):
    if not present(path):
        return []
    require(stat.S_ISDIR(info(path).st_mode), "expected a directory")
    files = []
    for item in path.iterdir():
        require(len(files) < 4096, "directory exceeds 4096 entries")
        files.append(item)
    return sorted(files, key=lambda p: p.name.lower())


def text(path, limit):
    require(present(path), "missing file")
    return read(path, limit).decode("utf-8-sig")


def ini(path, section):
    config = configparser.ConfigParser(interpolation=None, inline_comment_prefixes=("#", ";"))
    config.read_string(text(path, 65536))
    require(config.has_section(section), f"missing [{section}]")
    return config[section]


def normal(value):
    return value.strip().replace("\\", "/").removeprefix("./").rstrip("/").lower()


def slug(value):
    require(isinstance(value, str) and re.fullmatch(r"[A-Za-z0-9_.-]{1,128}", value)
            and not value.startswith(".") and not value.endswith("."), "invalid DUET ID")
    return value


def index(path, mount):
    fields = text(path, 4 * MIB).split()
    require(len(fields) >= 2 and len(fields) % 2 == 0 and fields[0] == "DUET-MOUNT-1",
            "invalid DUET mount index")
    require(present(mount) and stat.S_ISDIR(info(mount).st_mode), "missing Mount directory")
    meta = info(mount)
    # DUET stores the 32-bit volume serial and the 64-bit Windows file index.
    identity = f"{meta.st_dev & 0xffffffff}-{meta.st_ino & 0xffffffffffffffff}"
    require(slug(fields[1]) == identity, "mount directory identity mismatch")
    active, rejected = set(), 0
    for key, digest in zip(fields[2::2], fields[3::2]):
        require(re.fullmatch("[a-f0-9]{64}", digest), "invalid index digest")
        if key == "!":
            rejected += 1
            continue
        key = slug(key).lower()
        require(key not in active, "duplicate index entry")
        active.add(key)
    return active, rejected


def catalog(profiles):
    p = profiles / f"{BUILD}.json"
    require(present(p), "missing VISE build profile")
    profile = object_file(p, 2 * MIB)
    require(profile.get("schema") == "vise.profile.v1" and profile.get("build") == BUILD and
            profile.get("executable") == "game_scarlett_master.exe" and
            profile.get("pe_image_size") == 184995840 and
            str(profile.get("coff_timestamp")).lower() in ("0x6af783d4", "1794606036"),
            "expected Scarlett 1.0.2.1 profile metadata")
    p = profiles / f"natives.{BUILD}.json"
    require(present(p), "missing VISE native map")
    data = object_file(p, 16 * MIB)
    rows = data.get("natives")
    require(data.get("schema") == "vise.native_map.v1" and data.get("build") == BUILD and
            isinstance(rows, list) and 0 < len(rows) <= 100000, "invalid VISE map header")
    ids = set()
    for row in rows:
        key = row.get("hash") if isinstance(row, dict) else None
        require(isinstance(key, str) and re.fullmatch(r"0x[0-9a-fA-F]{1,16}", key),
                "invalid native ID")
        ids.add(int(key, 16))
    require(len(ids) == len(rows), "duplicate VISE native ID")
    table = object_file(DATABASE, 32 * MIB).get("natives")
    require(isinstance(table, dict) and len(table) == 6829, "unexpected SDK catalog")
    sdk, denied = set(), set()
    for row in table.values():
        key = row.get("id") if isinstance(row, dict) else None
        require(isinstance(key, str) and re.fullmatch(r"0x[0-9a-fA-F]{1,16}", key),
                "invalid SDK native ID")
        sdk.add(int(key, 16))
        if row.get("deny"):
            denied.add(int(key, 16))
    require(len(sdk) == len(table), "duplicate SDK ID")
    return {"build": BUILD, "common_ids": len(ids & sdk), "sdk_only": len(sdk - ids),
            "vise_only": len(ids - sdk), "denied_in_sdk": len(denied & ids)}


def asset(key):
    require(isinstance(key, str) and len(key) <= 208 and
            re.fullmatch(r"(stream/[a-z0-9_+.-]+\.(zkit|zdd|zfid|zsm)|platform/[a-z0-9_+./-]+\.zmt)", key),
            "unexpected asset key")
    parts = key.split("/")
    require(len(parts) <= 14 and all("." not in s for s in parts[:-1]), "invalid asset path")
    for part in parts:
        require(0 < len(part) <= 128 and not part.startswith(".") and not part.endswith(".")
                and not re.fullmatch("aux|con|prn|nul|com[0-9]|lpt[0-9]", part.split(".")[0]),
                "unsafe asset path")
    return key


class Audit:
    def __init__(self, root):
        self.root = root
        self.report = {"status": "unchecked", "binaries": {}, "issues": [],
                       "static_only": True, "runtime_verified": False}
        self.read_budget = 256 * MIB

    def note(self, code, path, message, level="error"):
        require(len(self.report["issues"]) < 1024, "too many findings")
        self.report["issues"].append({"level": level, "code": code,
                                     "path": path.relative_to(self.root).as_posix(),
                                     "message": str(message)[:320]})

    def binary(self, path, required, optional=()):
        try:
            require(present(path), "missing file")
            data = read(path, min(128 * MIB, self.read_budget))
            self.read_budget -= len(data)
            row = {"notes": []}
            inspect_pe(data, row, required | set(optional))
            self.report["binaries"][path.relative_to(self.root).as_posix()] = row
            missing = required.difference(row["exports"])
            require(not missing, "missing exports " + ", ".join(sorted(missing)))
            return hashlib.sha256(data).digest()
        except ERRORS as exc:
            self.note("binary", path, exc)
            return None

    def routes(self):
        root = self.root
        vise = root / "bin/vise_core.dll"
        shvi = root / "mods/ScriptHookVI.dll"
        have_vise, have_shvi = present(vise), present(shvi)
        if have_vise:
            self.binary(vise, VISE_CORE)
            config = root / "bin/vise.ini"
            if present(config):
                cfg = ini(config, "vise")
                for option, default in (("plugins_dir", "plugins"), ("profiles_dir", "profiles")):
                    if normal(cfg.get(option, default)) != default:
                        self.note("custom_directory", config, f"cannot verify custom {option}")
            profiles = root / "bin/profiles"
            try:
                counts = self.report["catalog"] = catalog(profiles)
                if counts["sdk_only"] or counts["vise_only"]:
                    self.note("id_difference", profiles, "VISE and SDK native ID sets differ", "warning")
            except ERRORS as exc:
                self.note("catalog", profiles, exc)
        if have_shvi:
            self.binary(shvi, {"shvi_get_api"}, {"shvi_query_service"})
        if not have_shvi and not have_vise:
            self.note("no_host", root, "no VISE core or ScriptHookVI.dll")
        folders = [root / VISE, root / SHVI / "plugins", root / LEGACY / "plugins"]
        files = [{p.name.lower(): p for p in listing(folder) if p.suffix.lower() == ".asi"}
                 for folder in folders]
        selected = 2 if not files[1] and files[2] and not present(root / SHVI / "safe_mode.on") else 1
        safe = present(folders[selected].parent / "safe_mode.on")
        self.report["hosts"] = {"vise": have_vise, "shvi": have_shvi, "safe_mode": safe,
                                "shvi_directory": folders[selected].relative_to(root).as_posix()}
        candidates = []
        for i, entries in enumerate(files):
            path = entries.get("duet.asi")
            if not path:
                continue
            if i and (i != selected or safe):
                self.note("inactive_copy", path, "SHVI directory inactive or safe mode enabled", "warning")
                continue
            if i:
                row = {"api": "auto", "notes": [], "id": "duet"}
                try:
                    present(path)
                    manifest(path, row)
                    sidecar = path.with_suffix(".shvi.json")
                    if present(sidecar):
                        caps = object_file(sidecar, 65536).get("capabilities", [])
                        require(isinstance(caps, list) and all(isinstance(c, str) for c in caps),
                                "invalid capabilities")
                        if {"host.portable", "host.vise"}.intersection(c.lower() for c in caps):
                            self.note("wrong_host", sidecar, "the integrated guest route needs host.larp")
                except ERRORS as exc:
                    if str(exc) == "disabled by manifest":
                        self.note("inactive_copy", path, exc, "warning")
                        continue
                    self.note("manifest", path, exc)
                if row["api"] != "vise":
                    self.note("guest_opt_in", path, "VISE guest requires explicit api=vise")
                if not have_shvi or "shvi_query_service" not in self.report["binaries"].get(
                        "mods/ScriptHookVI.dll", {}).get("exports", []):
                    self.note("guest_host", shvi, "SHVI guest support unavailable or unknown")
                if have_vise:
                    self.note("guest_ownership", path, "a separate VISE core may own this guest")
            elif not have_vise:
                self.note("missing_vise", vise, "the standard VISE plugin directory needs a VISE host")
            candidates.append(i)
        self.report["routes"] = [folders[i].relative_to(root).as_posix() for i in candidates]
        if len(candidates) > 1:
            self.note("duplicate_editor", root, "more than one DUET candidate")
        if not candidates:
            self.note("no_editor", root, "no eligible duet.asi in the standard plugin directories")
        for i in candidates:
            folder = folders[i]
            digest = self.binary(folder / "duet.asi", VISE_PLUGIN)
            self.binary(folder / "duet_core/duet_core.dll", DUET_CORE)
            for j, entries in enumerate(files):
                if (not j and not have_vise) or (j and (not have_shvi or j != selected or safe)):
                    continue
                for name, path in entries.items():
                    if name in EDITORS:
                        self.note("editor_conflict", path, "another appearance editor is present")
                    if name != "duet.asi" and digest and info(path).st_size == info(folder / "duet.asi").st_size:
                        require(info(path).st_size <= self.read_budget, "binary comparison budget exceeded")
                        data = read(path, self.read_budget)
                        self.read_budget -= len(data)
                        if hashlib.sha256(data).digest() == digest:
                            self.note("renamed_copy", path, "identical DUET loader under another name")
            if i and "vise-vfs.asi" in files[i]:
                self.note("unsupported_vfs", files[i]["vise-vfs.asi"], "guest mode cannot provide VISE-VFS")
            if i:
                self.note("experimental_guest", folder, "guest ABI and gameplay need runtime validation", "warning")
            self.packs(folder, i == 0)

    def packs(self, folder, vise):
        base = folder / "DUET"
        if not present(base):
            self.note("no_library", base, "no DUET data directory, character kits not assessed", "warning")
            return
        title = base / "title.id"
        overlay = slug(text(title, 512).rstrip("\r\n")) if present(title) else ""
        records, mount = base / "active.tsv", base / "Mount"
        active, rejected = index(records, mount) if present(records) else (set(), 0)
        stats = {"characters": 0, "kits": 0, "active_kits": len(active), "rejected": rejected,
                 "title_overlay": overlay, "mounted_stream": 0, "mounted_platform": 0}
        self.report.setdefault("libraries", {})[base.relative_to(self.root).as_posix()] = stats
        if rejected:
            self.note("rejected_kits", records, "mount index contains rejected snapshots", "warning")
        ids, merged, overlays = set(), {}, set()
        budget = 32 * MIB
        for directory in listing(base / "Characters"):
            if not stat.S_ISDIR(info(directory).st_mode):
                continue
            source = directory / "manifest.json"
            try:
                require(present(source), "missing character manifest")
                budget -= info(source).st_size
                require(budget >= 0, "manifest budget exceeded")
                data = object_file(source, MIB)
                require(type(data.get("schema")) is int and data["schema"] == 1 and
                        data.get("type") in ("npc", "preset", "kit"), "unknown schema or type")
                key = slug(data.get("id")).lower()
                require(key not in ids, "duplicate character ID")
                ids.add(key)
                stats["characters"] += 1
                if data["type"] != "kit":
                    require(key not in active, "unexpected non-kit in mount index")
                    continue
                stats["kits"] += 1
                match = data.get("overlay", "")
                if match != "":
                    overlays.add(slug(match))
                if key not in active:
                    self.note("inactive_kit", source, "kit not listed in active.tsv", "warning")
                    continue
                require(not match or match == overlay, "active kit has no matching title.id")
                files = data.get("files")
                require(isinstance(files, dict) and 0 < len(files) <= 8192, "invalid kit inventory")
                for name, digest in files.items():
                    name = asset(name)
                    require(isinstance(digest, str) and re.fullmatch("[a-f0-9]{64}", digest),
                            "invalid asset digest")
                    if name in merged:
                        require(merged[name] == digest, "conflicting active assets")
                        continue
                    require(len(merged) < 8192, "mounted inventory exceeds 8192 files")
                    merged[name] = digest
                    path = mount / name
                    if not present(path) or not stat.S_ISREG(info(path).st_mode) or info(path).st_size == 0:
                        self.note("missing_asset", path, "missing or empty indexed asset")
                    else:
                        stats["mounted_" + name.split("/")[0]] += 1
            except ERRORS as exc:
                self.note("character", source, exc)
        if active - ids:
            self.note("stale_index", records, "active kit is absent from Characters")
        if overlay:
            if overlay not in overlays:
                self.note("unknown_overlay", title, "no declared kit matches title.id")
            view = self.root / "DUET-data/View"
            game = self.root / "game-dir.txt"
            title_image = view / "game_scarlett_master.exe"
            if not present(title_image) or not stat.S_ISREG(info(title_image).st_mode):
                self.note("missing_view", view, "title overlay requires a prepared title view")
            if not present(game) or normal(text(game, 65536)) != normal(str(view)):
                self.note("title_selection", game, "cannot confirm that the configured title directory is View")
        if not active:
            if present(mount) and listing(mount):
                self.note("unindexed_mount", mount, "mount contains entries without active kit metadata")
            return
        if not vise:
            self.note("needs_vfs", base, "active kits require an independent resource host")
            return
        self.binary(folder / "vise-vfs.asi", VISE_PLUGIN)
        config = self.root / "bin/vise-vfs.ini"
        try:
            cfg = ini(config, "vfs")
            require(cfg.getboolean("enabled", False), "VFS not explicitly enabled")
            require(normal(cfg.get("mods_dir", "")) == "plugins/duet/mount", "unexpected mods_dir")
            if any(name.startswith("stream/") for name in merged):
                require(cfg.getboolean("enable_stream_overrides", False), "stream overrides not enabled")
                require(normal(cfg.get("stream_dir", "")) == "plugins/duet/mount/stream",
                        "unexpected stream_dir")
            require(cfg.getint("max_files", 8192) >= len(merged), "VFS file limit below declared asset count")
        except ERRORS as exc:
            self.note("vfs_config", config, exc)

    def run(self):
        try:
            require(present(self.root) and stat.S_ISDIR(info(self.root).st_mode), "invalid Larp root")
            require(present(self.root / "bin/larp.exe") and
                    stat.S_ISREG(info(self.root / "bin/larp.exe").st_mode), "expected bin/larp.exe")
            self.routes()
        except ERRORS as exc:
            self.report["issues"].append({"level": "error", "code": "layout",
                                          "path": ".", "message": str(exc)[:320]})
        blocked = any(f["level"] == "error" for f in self.report["issues"])
        self.report["status"] = "blocked" if blocked else "review" if self.report["issues"] else "candidate"
        return self.report


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="local Larp directory containing bin and mods")
    parser.add_argument("--json", action="store_true", help="emit a structured report")
    args = parser.parse_args(argv)
    root = Path(os.path.abspath(args.root))
    if str(root).startswith(("\\\\", "//")) or ".." in args.root.parts:
        parser.error("choose a local path without parent traversal")
    report = Audit(root).run()
    if args.json:
        print(json.dumps(report, indent=2))
    else:
        print(f"DUET static preflight | {report['status']}")
        for path, row in report["binaries"].items():
            print(f"{path} | {row['architecture']} | {', '.join(row['exports'])}")
        for key in ("hosts", "routes", "catalog", "libraries"):
            if key in report:
                print(f"{key} | {json.dumps(report[key], sort_keys=True)}")
        for issue in report["issues"]:
            print("{level} | {code} | {path} | {message}".format(**issue))
        print("Static metadata only. Host behavior, title content and runtime compatibility are unverified.")
    return int(report["status"] == "blocked")


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(errors="backslashreplace")
    raise SystemExit(main())
