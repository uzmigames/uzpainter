"""The licence the installer shows, `License.rtf`: the Apache License, the terms for the Microsoft
files, and Microsoft's own text for the Agility SDK, which users have to accept.

    python -m tools.installer.license_rtf
"""

from __future__ import annotations

from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
SHOWN = ("LICENSE", "MICROSOFT-TERMS.txt", "thirdparty/agility/LICENSE.txt")
TARGET = "tools/installer/License.rtf"


def _escaped(char: str) -> str:
    if char in "\\{}":
        return "\\" + char
    return char if ord(char) < 128 else f"\\u{ord(char)}?"


def render(root: Path) -> str:
    texts = [(root / path).read_text(encoding="utf-8-sig").strip("\n") for path in SHOWN]
    body = f"\n\n{'_' * 78}\n\n".join(texts)
    lines = "".join("".join(map(_escaped, line)) + "\\par\n" for line in body.split("\n"))
    return "{\\rtf1\\ansi\\deff0{\\fonttbl{\\f0 Consolas;}}\\fs16\n" + lines + "}\n"


if __name__ == "__main__":
    (REPO_ROOT / TARGET).write_bytes(render(REPO_ROOT).encode("ascii"))
