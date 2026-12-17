"""Build the reproducible, offline source package embedded as RCDATA 103."""

from __future__ import annotations

import argparse
from pathlib import Path, PurePosixPath
from tempfile import NamedTemporaryFile
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

ROOT = Path(__file__).resolve().parents[1]
MANIFEST = "cmake/sources.txt"
FIXED_TIME = (2026, 12, 17, 0, 0, 0)


def distribution(root: Path = ROOT) -> list[str]:
    """Read the same explicit source set as CMake and reject unsafe paths."""
    root = root.resolve()
    entries = (root / MANIFEST).read_text(encoding="utf-8").splitlines()
    if entries != sorted(set(entries)) or len({s.casefold() for s in entries}) != len(entries):
        raise ValueError("The source manifest must be sorted and unique")
    required = {MANIFEST, "CMakeLists.txt", "tools/pack_sources.py", "LICENSE",
                "NOTICE.txt", "data/vi.json", "data/LICENSE", "src/core/core_main.cpp"}
    if missing := required.difference(entries):
        raise ValueError(f"Missing distribution inputs: {sorted(missing)}")
    for name in entries:
        rel = PurePosixPath(name)
        if (not name or name != rel.as_posix() or rel.is_absolute()
                or ".." in rel.parts or any(c in name for c in "\\:;")):
            raise ValueError(f"Invalid source path: {name!r}")
        path = root / name
        if not path.is_file() or path.resolve() != path:
            raise ValueError(f"Expected a regular file inside the source tree: {name}")
        if rel.name != "LICENSE" and rel.suffix not in {
            ".txt", ".cmake", ".c", ".cpp", ".h", ".hpp", ".inc", ".in", ".json", ".py"
        }:
            raise ValueError(f"Unsupported source file: {name}")
    return entries


def pack(destination: Path) -> None:
    entries = distribution()
    destination = destination.resolve()
    if destination in (ROOT / name for name in entries):
        raise ValueError("Source and destination paths must differ")
    destination.parent.mkdir(parents=True, exist_ok=True)
    with NamedTemporaryFile(dir=destination.parent, delete=False) as tmp:
        pending = Path(tmp.name)
    try:
        with ZipFile(pending, "w") as bundle:
            for name in entries:
                data = (ROOT / name).read_bytes()
                if b"\0" in data:
                    raise ValueError(f"Binary file in source manifest: {name}")
                data.decode("utf-8")
                info = ZipInfo(name, FIXED_TIME)
                info.create_system = 3
                info.external_attr = 0o100644 << 16
                bundle.writestr(info, data, compress_type=ZIP_DEFLATED, compresslevel=9)
        pending.replace(destination)
    finally:
        pending.unlink(missing_ok=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    pack(parser.parse_args().output)
