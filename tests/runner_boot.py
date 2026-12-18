"""Run an empty Windows fixture under each process name without a game or runner."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def check(driver, runtime, image, target, expected=None, *, home=None, extra=None,
          safe=False, duplicate=None, name="ScriptHookVI.dll"):
    with tempfile.TemporaryDirectory(prefix="runner-", dir=driver.parent) as tmp:
        root = Path(tmp)
        exe = root / "bin" / image
        exe.parent.mkdir()
        shutil.copyfile(driver, exe)
        env = os.environ.copy()
        for key in ("LARP_MODS_DIR", "DARNER_HOME", "VICTORY_HOME"):
            env.pop(key, None)
        env["LOCALAPPDATA"] = str(root / "local")
        if home:
            env[home] = (root / "my home").as_posix() + "/"
        if extra:
            env["LARP_MODS_DIR"] = str(root / extra)
        dll = root / target / name
        dll.parent.mkdir(parents=True)
        shutil.copyfile(runtime, dll)
        data = dll.parent / "ScriptHookVI"
        if safe:
            data.mkdir()
            (data / "safe_mode.on").touch()
        args = [exe, "--owner" if expected else "--ignore", dll]
        if duplicate:
            other = root / duplicate / "ScriptHookVI.dll"
            other.parent.mkdir(parents=True)
            shutil.copyfile(runtime, other)
            args.append(other)
        proc = subprocess.run(args, env=env, cwd=root, timeout=15, check=False,
                              creationflags=subprocess.CREATE_NO_WINDOW)
        if proc.returncode:
            raise AssertionError(f"{image}, {target}: child exited with {proc.returncode}")
        if not expected:
            if data.exists():
                raise AssertionError(f"unexpected startup for {image}, {target}")
            return
        text = (data / "shvi.log").read_text(encoding="utf-8")
        if f"runner: host={expected}" not in text:
            raise AssertionError(text)
        if ("Safe mode:" if safe else "no game hooks installed") not in text:
            raise AssertionError(text)
        if "story tick completed:" in text or "Waiting for the title" in text:
            raise AssertionError(text)
        if duplicate and (other.parent / "ScriptHookVI").exists():
            raise AssertionError("the second copy also started a session")


def main():
    driver, runtime = (Path(arg).resolve(strict=True) for arg in sys.argv[1:])
    cases = [
        ("larp.exe", "mods", "larp layout=parent", {}),
        ("LARP.EXE", "bin/mOdS", "larp layout=adjacent", {}),
        ("larp.exe", "local/larp/mods", "larp layout=appdata", {}),
        ("vodka.exe", "bin/mods", "vodka layout=adjacent", {}),
        ("vodka.exe", "custom path", "vodka layout=extra", {"extra": "custom path"}),
        ("darner.exe", "local/darner/mods", "darner layout=appdata", {}),
        ("darner.exe", "my home/mods", "darner layout=home", {"home": "DARNER_HOME"}),
        ("victory.exe", "local/victory/mods", "victory layout=appdata", {}),
        ("victory-nvidia.exe", "my home/mods", "victory layout=home", {"home": "VICTORY_HOME"}),
        ("victory-amd.exe", "local/victory/mods", "victory layout=appdata", {}),
        ("larp.exe", "mods", "larp layout=parent", {"safe": True, "duplicate": "bin/mods"}),
        ("vodka.exe", "bin/mods", "vodka layout=adjacent", {"safe": True}),
        ("darner.exe", "local/darner/mods", "darner layout=appdata", {"safe": True}),
        ("victory.exe", "local/victory/mods", "victory layout=appdata", {"safe": True}),
        ("vodka.exe", "mods", None, {}),
        ("launcher.exe", "bin/mods", None, {}),
        ("larp.exe", "other/mods", None, {}),
        ("larp.exe", "local/darner/mods", None, {}),
        ("darner.exe", "local/darner/mods", None, {"home": "DARNER_HOME"}),
        ("victory.exe", "bin/mods", None, {}),
        ("victory-helper.exe", "local/victory/mods", None, {}),
        ("vodka.exe", "custom", None, {"extra": "custom2"}),
        ("larp.exe", "mods", None, {"name": "Other.dll"}),
    ]
    for image, folder, expected, options in cases:
        check(driver, runtime, image, folder, expected, **options)
    print(f"PASS: {len(cases)} synthetic Windows process and DLL layouts")


if __name__ == "__main__":
    main()
