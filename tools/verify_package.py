"""Check the built DLL against the checkout using Python and the Windows SDK APIs."""

from __future__ import annotations

import argparse
import ctypes as ct
from hashlib import sha256
from io import BytesIO
import json
from pathlib import Path
import sys
from zipfile import ZipFile

from pack_sources import ROOT, distribution

sys.path.insert(0, str(ROOT / "sdk/tools"))
from check import inspect_pe

CATALOG_SHA256 = "d39da56e9d8fc8e50b5799d1bf8130b9c81d79a2a9a03be53afb0f5cf0cbbd88"


def resources(dll: Path) -> dict[int, bytes]:
    """Read resource data without executing the DLL entry point."""
    api = ct.WinDLL("kernel32", use_last_error=True)
    ptr = ct.c_void_p
    dword = ct.c_uint32

    def bind(name: str, result, *args):
        function = getattr(api, name)
        function.argtypes = args
        function.restype = result
        return function

    load = bind("LoadLibraryExW", ptr, ct.c_wchar_p, ptr, dword)
    free = bind("FreeLibrary", ct.c_int, ptr)
    find = bind("FindResourceW", ptr, ptr, ptr, ptr)
    size = bind("SizeofResource", dword, ptr, ptr)
    fetch = bind("LoadResource", ptr, ptr, ptr)
    lock = bind("LockResource", ptr, ptr)
    module = load(str(dll.resolve(strict=True)), None, 0x02 | 0x20)
    if not module:
        raise ct.WinError(ct.get_last_error())
    result = {}
    try:
        for key in range(101, 106):
            item = find(module, key, 10)  # RT_RCDATA
            length = size(module, item) if item else 0
            handle = fetch(module, item) if length else None
            address = lock(handle) if handle else None
            if not address:
                raise ValueError(f"Missing or empty resource {key}")
            result[key] = ct.string_at(address, length)
    finally:
        free(module)
    return result


def verify(dll: Path) -> None:
    table = {}
    expected_exports = {"shvi_get_api", "shvi_query_service"}
    inspect_pe(dll.read_bytes(), table, expected_exports | {"check_synthetic_session"})
    if set(table["exports"]) != expected_exports:
        raise ValueError("Missing player exports or detected a synthetic test host")
    data = resources(dll)
    for key, name in {101: "NOTICE.txt", 102: "data/vi.json",
                      104: "LICENSE", 105: "data/LICENSE"}.items():
        if data[key] != (ROOT / name).read_bytes():
            raise ValueError(f"Resource {key} differs from {name}")
    if sha256(data[102]).hexdigest() != CATALOG_SHA256:
        raise ValueError("The catalog digest changed. Review the build profile and provenance.")
    natives = json.loads(data[102])["natives"].values()
    if len(natives) != 6829 or len({n["id"] for n in natives}) != 6829:
        raise ValueError("Unexpected native ID count")
    if sum(bool(n.get("deny")) for n in natives) != 2:
        raise ValueError("Unexpected count of denied native IDs")

    expected = distribution()
    with ZipFile(BytesIO(data[103])) as archive:
        if archive.namelist() != expected:
            raise ValueError("Embedded source list differs from the distribution manifest")
        for name in expected:
            if archive.read(name) != (ROOT / name).read_bytes():
                raise ValueError(f"Source drift in {name}")
    print(f"Verified resources 101-105 and {len(expected)} source files")
    print(f"Source ZIP SHA-256  {sha256(data[103]).hexdigest()}")
    print(f"DLL SHA-256         {sha256(dll.read_bytes()).hexdigest()}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", type=Path)
    verify(parser.parse_args().dll)
