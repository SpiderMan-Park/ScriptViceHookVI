"""Drive a trusted SessionProbe binary in the isolated, test-only profile."""
import ctypes
from pathlib import Path
import shutil
import sys
import tempfile


def main():
    _, family, fixture, asi, manifest = sys.argv
    library = ctypes.WinDLL(str(Path(fixture).resolve(strict=True)))
    run = library.check_synthetic_session
    run.argtypes = [ctypes.c_char_p, ctypes.c_wchar_p]
    run.restype = None
    with tempfile.TemporaryDirectory(prefix="probe-") as tmp:
        root = Path(tmp)
        plugins = root / "plugins"
        plugins.mkdir()
        shutil.copyfile(asi, plugins / "SessionProbe.asi")
        shutil.copyfile(manifest, plugins / "SessionProbe.shvi.json")
        run(family.encode("ascii"), str(root))
        print((root / "fixture.log").read_text(encoding="utf-8"))


if __name__ == "__main__":
    main()
