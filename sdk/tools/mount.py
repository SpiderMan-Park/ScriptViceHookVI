"""Stage loose files for shvi.mount or a separate VFS host. No live game writes."""
import argparse
from pathlib import Path
import re
import sys
import time

sys.dont_write_bytecode = True
from packs import (BUILD, MIB, Entry, digest, directory, encode, inspect_catalog,
                   json_object, local, read, relative, require, transfer)


def path_key(raw):
    key = relative(raw).lower()
    require(len(key) <= 240 and re.fullmatch(
        r"(stream/[a-z0-9_+.-]+|(?:platform|common)/(?:[a-z0-9_+-]+/)*[a-z0-9_+.-]+)"
        r"\.(?:z[a-z0-9]{1,8}|meta|xml|dat)", key), f"unsupported loose-file path {key}")
    require(not key.split("/")[-1].startswith("."), "hidden file name")
    require(not key.endswith((".zip", ".zsh")), "unsupported file type")
    return key


def layout(active):
    files, targets = {}, {}
    title = None

    def add(path, entry, owner):
        name = path_key(path)
        require(entry.size > 0, f"empty payload {name}")
        require(entry.size <= 16 * 1024 * MIB, f"file exceeds 16 GiB at {name}")
        prior, owners = files.setdefault(name, (entry, []))
        require(entry.sha == prior.sha, f"conflicting loose files at {name}")
        owners.append(owner)
        require(len(files) <= 8192, "stage exceeds 8192 loose files")

    for pack_id, (_, entries) in sorted(active.items()):
        for key, entry in entries.items():
            if key.startswith("vfs/"):
                add(key[4:], entry, pack_id)
        prefix = f"characters/{pack_id}/"
        if prefix + "index" not in entries or prefix + "manifest" not in entries:
            continue
        def record(key):
            entry = entries[prefix + key]
            raw = entry.source if isinstance(entry.source, bytes) else read(entry.source)
            require(Entry.text(raw).sha == entry.sha, "changed character metadata")
            return json_object(raw)
        index = record("index")
        manifest = record("manifest")
        assets = index.get("assets")
        require(manifest.get("id") == index.get("id") == pack_id and isinstance(assets, dict),
                "character index does not match its manifest")
        original = manifest.get("files", {})
        require(isinstance(original, dict) and len(original) == len(assets) and
                {relative(p).lower(): digest(v) for p, v in original.items()} ==
                {k: v["sha256"] for k, v in assets.items()}, "character asset list mismatch")
        for path, spec in assets.items():
            entry = entries[spec["key"]]
            require(entry.sha == spec["sha256"], "asset digest mismatch")
            add(path, entry, pack_id)
        external = index.get("external_title", {})
        if manifest.get("overlay") or external:
            required = manifest.get("overlay")
            require(required and required == index.get("title_id") and external and
                    (title is None or required == title), "invalid or incompatible title requirement")
            title = required
            for path, spec in external.items():
                key = relative(path).lower()
                require(key == "packs.rpf" or re.fullmatch(r"data/[a-z0-9_./-]+\.ttpf", key),
                        "unsupported external title path")
                expected = digest(spec["target"])
                require(targets.setdefault(key, expected) == expected, "incompatible external targets")
    require(files, "no loose assets declared")
    require(len(targets) <= 8192, "too many external title targets")
    require(sum(len(ids) for _, ids in files.values()) <= 32768, "stage exceeds 32768 owner records")
    return files, title, targets


def verify_targets(targets, root, rate):
    # Streaming only. Do not load title data into a pack or write back to a title.
    start, total = time.monotonic(), 0
    def pace(chunk):
        nonlocal total
        total += len(chunk)
        if rate:
            delay = total / (rate * MIB) - (time.monotonic() - start)
            if delay > 0:
                time.sleep(delay)
    for key, expected in sorted(targets.items()):
        _, value, _ = transfer(root / key, write=pace)
        require(value == expected, f"external title digest mismatch for {key}")


def run(args):
    active = {}
    source = directory(local(args.root))
    options = argparse.Namespace(root=source, mode=args.mode, build=args.build,
                                 metadata_only=False, baseline=None, out=None)
    inspect_catalog(options, collect=active)
    files, title, targets = layout(active)
    summary = dict(game_build=args.build, files=len(files), stream=sum(k.startswith("stream/") for k in files),
                   total_bytes=sum(e.size for e, _ in files.values()), title_id=title,
                   external_required=len(targets), external_verified=0, compared=0,
                   staged=False, runtime_verified=False)
    require(summary["total_bytes"] <= 64 * 1024 * MIB, "stage exceeds 64 GiB")
    require(0 <= args.rate <= 4096, "invalid MiB/s limit")
    view = directory(local(args.title_view)) if args.title_view else None
    if view and targets:
        verify_targets(targets, view, args.rate)
        summary["external_verified"] = len(targets)
    if args.against:
        root = directory(local(args.against))
        for key, (entry, _) in sorted(files.items()):
            require(Entry.file(root / key).sha == entry.sha, f"loose-file digest mismatch for {key}")
            summary["compared"] += 1
    if args.out:
        require(not targets or view, "verify a prepared --title-view before staging this kit")
        dest = local(args.out)
        require(source != dest and source not in dest.parents and
                (not view or (dest != view and view not in dest.parents)), "output must be outside input")
        directory(dest.parent)
        records = [dict(path=k, owners=owners, sha256=e.sha, bytes=e.size)
                   for k, (e, owners) in sorted(files.items())]
        receipt = encode(dict(summary, entries=records, staged=True))
        require(len(receipt) <= 8 * MIB, "receipt exceeds 8 MiB")
        dest.mkdir()
        pending = directory(dest) / ".pending"
        pending.mkdir()
        for key, (entry, _) in sorted(files.items()):
            target = directory(pending)
            for part in key.split("/")[:-1]:
                target = target / part
                target.mkdir(exist_ok=True)
                directory(target)
            entry.save(target / key.split("/")[-1])
        with (directory(dest) / "receipt.json").open("xb") as output:
            output.write(receipt)
        directory(pending).rename(dest / "Mount")
        summary["staged"] = True
    return summary


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("check", "duet"))
    parser.add_argument("root", help="SHVI packs directory or DUET Characters directory")
    parser.add_argument("--title-view", help="prepared target title tree to compare read-only")
    parser.add_argument("--rate", type=int, default=48, help="title check limit in MiB/s, 0 for unlimited")
    parser.add_argument("--build", type=int, default=BUILD)
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--against", help="verify expected files in an existing mount without changing it")
    group.add_argument("--out", help="create an absent, private staging directory with a Mount subfolder")
    args = parser.parse_args(argv)
    try:
        result = run(args)
    except (OSError, ValueError, KeyError, TypeError, RecursionError) as exc:
        print(encode({"error": str(exc)}).decode().strip())
        return 1
    print(encode(result).decode().strip())
    return 0


if __name__ == "__main__":
    sys.exit(main())
