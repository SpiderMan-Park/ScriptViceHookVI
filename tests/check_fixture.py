"""The synthetic session DLL embeds the same resources as a build. Never ship it."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from verify_package import verify


try:
    verify(Path(sys.argv[1]))
except ValueError as exc:
    if "synthetic test host" not in str(exc):
        raise
else:
    raise AssertionError("Synthetic DLL passed the player distribution check")
