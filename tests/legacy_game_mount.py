"""Inspect a legacy GameMount.2 stage against its DUET inputs and prepared title.

The independent loader ignores this tool's output.
"""
import argparse
from hashlib import sha256
import re
import sys

sys.dont_write_bytecode = True
from check import TITLE_IMAGE, profile
from mount import layout, verify_targets
from packs import (BUILD, MIB, digest, directory, duet_inventory, encode, inspect_catalog,
                   local, read, require, transfer)

TABLES = frozenset((
    "platform/data/metadata/pedskinappearance.zmt",
    "platform/packs/base/data/character_kits_streamed.zmt",
    "platform/packs/base/data/kitped_definitions.zmt",
    "platform/packs/base/data/metapeds.zmt",
    "platform/packs/base/models/metapeds_cutscene_a_f.zmt",
    "platform/packs/base/compound_textures/character_textures_cs_mr.zmt",
    "platform/packs/base/compound_textures/character_textures_hand.zmt",
))


def review(stage, characters, view, expect=None, rate=64):
    stage = directory(local(stage))
    view = directory(local(view))
    require(0 <= rate <= 4096, "invalid title hash rate")
    receipt = read(stage / "receipt.json", 8 * MIB)
    fingerprint = sha256(receipt).hexdigest()
    if expect is not None:
        require(fingerprint == digest(expect), "receipt SHA-256 mismatch")
    title = profile(view / TITLE_IMAGE)
    require(title["matched"] and title["gameBuild"] == BUILD, "unsupported title executable")
    active = {}
    options = argparse.Namespace(root=directory(local(characters)), mode="duet", build=BUILD,
                                 metadata_only=False, baseline=None, out=None)
    inspect_catalog(options, collect=active)
    files, title_id, targets = layout(active)
    require(title_id and re.fullmatch("[a-z0-9][a-z0-9_.-]{0,62}", title_id) and
            not title_id.endswith(".") and targets, "expected a title-backed kit")
    require(1 < len(files) <= 253 and sum(row[0].size for row in files.values()) <= 1024*MIB,
            "invalid kit size")
    require(all(len(owners) == 1 for _, owners in files.values()) and
            len({owners[0] for _, owners in files.values()}) == 1,
            "provide one active kit with one owner")
    require(all(key == "packs.rpf" or re.fullmatch("data/ttdb/peds/[a-z0-9_+-]+[.]ttpf", key)
                for key in targets), "unsupported title target")
    tables = set(files).intersection(TABLES)
    streams = set(files) - tables
    require(tables and all(re.fullmatch(r"stream/[a-z0-9_+-]+\.(zkit|zfid|zdd|zsm)", name)
                           for name in streams), "unsupported character path or type")
    require(sum(name.endswith(".zkit") for name in streams) == 1, "expected exactly one kit model")
    entries = [dict(path=k, owners=owners, bytes=e.size, sha256=e.sha)
               for k, (e, owners) in sorted(files.items())]
    expected = encode(dict(game_build=BUILD, title_id=title_id, stream=len(streams), files=len(files),
                           external_verified=len(targets), external_required=len(targets),
                           staged=True, runtime_verified=False, compared=0, entries=entries,
                           total_bytes=sum(row["bytes"] for row in entries)))
    require(receipt == expected, "receipt differs from the supplied title and character declarations")
    tree = stage / "Mount"
    require(duet_inventory(tree, files) == files.keys(), "incomplete stage inventory")
    for item in entries:
        path = tree / item["path"]
        require(len(str(path).encode("utf-8")) <= 250, "game path exceeds 250 UTF-8 bytes")
        _, actual, length = transfer(path)
        require((actual, length) == (item["sha256"], item["bytes"]), f"stage mismatch at {item['path']}")
    verify_targets(targets, view, rate)
    require(receipt == read(stage / "receipt.json", 8*MIB), "receipt changed during verification")
    result = dict(receipt_sha256=fingerprint, title_id=title_id, build=BUILD, platform=len(tables),
                  stream=len(streams), verified_title_files=len(targets),
                  title_targets_sha256=sha256(encode(targets)).hexdigest(), live_verified=False)
    if expect is not None:
        result["reviewed_profile"] = [fingerprint, title_id, len(targets)]
    return result


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stage")
    parser.add_argument("--characters", required=True)
    parser.add_argument("--title-view", required=True)
    parser.add_argument("--rate", type=int, default=64, help="Title verification MiB/s, 0 for unlimited")
    parser.add_argument("--expect", help="Compare with an independently reviewed receipt SHA-256")
    args = parser.parse_args(argv)
    try:
        print(encode(review(args.stage, args.characters, args.title_view, args.expect, args.rate)).decode().strip())
        return 0
    except (OSError, ValueError, KeyError, TypeError, RecursionError) as exc:
        print(encode({"error": str(exc)}).decode().strip())
        return 1


if __name__ == "__main__":
    sys.exit(main())
