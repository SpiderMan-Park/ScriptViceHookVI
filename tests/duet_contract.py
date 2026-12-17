"""Build a test-only host check from the reviewed DUET 2.2.3 source."""
from hashlib import sha256
from pathlib import Path
import re
import sys


def generate(root, output):
    # Match a single reviewed entry point. Never copy the editor, its input
    # polling, drawing, file access, game integration or initialization.
    text = (root / "plugin.cpp").read_text(encoding="utf-8-sig")
    matches = re.findall(r'extern "C" __declspec\(dllexport\) int core_host_check'
                         r'\(const vise_host_api_v1\* host\)\n\{.*?\n\}', text, re.S)
    expected = "629ccdc9b1580b90ee2f537f0ceaf56a53b59b5b6845c20ed1969f25a8a64a51"
    if len(matches) != 1 or sha256(matches[0].encode()).hexdigest() != expected:
        raise ValueError("Unrecognized DUET core_host_check. Review this source revision before testing.")
    source = (root / "engine/game_api.inc").read_text(encoding="utf-8-sig")
    scopes = re.findall(r'namespace\s+nat\s*\{([^{}]+)\}', source)
    if not scopes:
        raise ValueError("Unexpected DUET native declarations")
    ids = []
    for line in "\n".join(scopes).splitlines():
        line = line.partition("//")[0].strip()
        if not line:
            continue
        match = re.fullmatch(r"constexpr uint64_t [A-Z0-9_]+\s*=\s*0x([0-9a-fA-F]{1,16})ULL;", line)
        if not match:
            raise ValueError("Unknown declaration in DUET native group")
        ids.append(int(match[1], 16))
    if len(ids) != 26 or len(set(ids)) != len(ids) or 0 in ids:
        raise ValueError("Expected the DUET 2.2.3 named native set")
    values = ",\n".join(f"    0x{key:016X}ULL" for key in ids)
    output.write_text('#include <vise.hpp>\n' + matches[0] +
                      '\nextern const uint64_t duetNativeIds[26] = {\n' + values + '\n};\n',
                      encoding="utf-8")


if __name__ == "__main__":
    generate(Path(sys.argv[1]), Path(sys.argv[2]))
