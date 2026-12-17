"""Inspect independent ASI downloads in memory. Never extract or run the files."""
import argparse
from collections import Counter
from hashlib import sha256
import io
import json
from pathlib import Path, PurePosixPath
import stat
import sys
from zipfile import BadZipFile, ZipFile, ZIP_STORED, ZIP_DEFLATED
import zlib

sys.dont_write_bytecode = True
from check import BUILD, MIB, apply_manifest, inspect_pe, read, require, unique

ERRORS = (OSError, ValueError, RecursionError, EOFError, BadZipFile, zlib.error, NotImplementedError)
LIMIT = 64 * MIB


def inspect_one(name, image, sidecar, build):
    row = dict(file=name, sha256=sha256(image).hexdigest(), api="auto",
               id=PurePosixPath(name).stem.lower(), status="candidate", notes=[])
    try:
        if sidecar is not None:
            apply_manifest(json.loads(sidecar.decode("utf-8-sig"), object_pairs_hook=unique), row, build)
        inspect_pe(image, row)
    except ERRORS as error:
        row.update(status="rejected", reason=str(error)[:256])
        if row["reason"] == "VISE entry requires an explicit api=vise manifest":
            row["status"] = "vise_opt_in_required"
    return row


def package(filename, data, build=BUILD):
    """Each ZIP is an independent package. Read only ASIs and their direct sidecars."""
    require(0 < len(data) <= LIMIT, "empty or oversized input")
    if filename.lower().endswith(".asi"):
        return [inspect_one(filename, data, None, build)]
    require(filename.lower().endswith(".zip"), "expected a ZIP or standalone ASI")
    with ZipFile(io.BytesIO(data)) as archive:
        require(len(archive.infolist()) <= 4096, "too many ZIP entries")
        members = {}
        cost = 0
        for entry in archive.infolist():
            path = entry.filename.replace("\\", "/")
            parts = path.rstrip("/").split("/")
            require(entry.orig_filename.replace("\\", "/") == path and len(path) <= 512 and
                    all(p not in {"", ".", ".."} and p == p.rstrip(" .") and ":" not in p
                        and p.isprintable() for p in parts), "unsafe ZIP name")
            require(not stat.S_ISLNK(entry.external_attr >> 16), "ZIP link refused")
            if entry.is_dir():
                continue
            key = path.casefold()
            require(key not in members, "ambiguous ZIP name")
            members[key] = entry
            if key.endswith((".asi", ".shvi.json")):
                require(entry.compress_type in (ZIP_STORED, ZIP_DEFLATED) and not entry.flag_bits & 1,
                        "encrypted or unsupported ZIP entry")
                maximum = 65536 if key.endswith(".json") else LIMIT
                require(0 < entry.file_size <= maximum, "empty or oversized plugin or manifest")
                cost += entry.file_size
                require(cost <= 2 * LIMIT, "ZIP payload limit exceeded")
        rows = []
        for key, entry in sorted(members.items()):
            if key.endswith(".asi"):
                manifest = members.get(key[:-4] + ".shvi.json")
                rows.append(inspect_one(entry.filename, archive.read(entry),
                                        archive.read(manifest) if manifest else None, build))
        return rows


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="+", type=Path)
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--build", type=int, default=BUILD)
    args = parser.parse_args(argv)
    if not 0 < args.build < 2**32:
        parser.error("build must be a positive 32-bit integer")
    results = []
    codes = Counter()
    digests = set()
    for path in args.files:
        item = {"name": path.name}
        results.append(item)
        try:
            data = read(path, LIMIT)
            item["sha256"] = sha256(data).hexdigest()
            rows = package(path.name, data, args.build)
            if not rows:
                codes["no_asi"] += 1
            item["results"] = rows
            for row in rows:
                codes[row["status"]] += 1
                digests.add(row["sha256"])
        except ERRORS as error:
            item["error"] = str(error)[:256]
            codes["error"] += 1
    if args.json:
        print(json.dumps(dict(static_only=True, build=args.build, counts=codes, unique_asi=len(digests),
                              packages=results), indent=2))
    else:
        for item in results:
            for row in item.get("results", []):
                print(f"{item['name']} | {row['file']} | {row['status']} | "
                      f"{row.get('reason', row.get('interface', '?'))}")
            if not item.get("results"):
                print(f"{item['name']} | {item.get('error', 'no ASIs')}")
        print(f"Static inspection only. {len(digests)} unique ASIs. No code was executed.")
    if codes["error"]:
        return 2
    return int(any(codes[k] for k in ("no_asi", "rejected", "vise_opt_in_required")))


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(errors="backslashreplace")
    raise SystemExit(main())
