"""The bake cases of `tests/fixtures/bake/cases.json` and what UzPainter makes of them today.

Each case is one texture set of an authored mesh baked by the CPU baker with `bake-files`
(`tests/bake/bake_feasibility_test.cpp`). `tests/bake/goldens.json` holds, per case, the SHA-256 of
the canonical result (every map, texel class and count) and the texel counts, which say what kind of
change it was when the hash differs. `test_bake_goldens.py` compares them.

After an intended change of the baker, and only then, write the values again and read the diff:

    zig build bake-feasibility-tests
    python tests/bake/golden_cases.py --write zig-out/bin/uzp-bake-feasibility-tests.exe
"""

from __future__ import annotations

import argparse
import json
import subprocess
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parents[2]
FIXTURES = REPO_ROOT / "tests" / "fixtures"
CASES = FIXTURES / "bake" / "cases.json"
GOLDENS = Path(__file__).with_name("goldens.json")


def load(path: Path) -> dict[str, Any]:
    data: dict[str, Any] = json.loads(path.read_text(encoding="utf-8"))
    return data


def bake(exe: Path, case: dict[str, Any], threads: int = 0) -> dict[str, Any]:
    """Bakes `case` and returns what `goldens.json` holds of it (`bake-files` prints the SHA-256 of
    the canonical result, so no file is written)."""
    command = [str(exe), "bake-files", "--low", str(FIXTURES / case["low"])]
    if "high" in case:
        command += ["--high", str(FIXTURES / case["high"])]
    command += case["options"]
    for value in case["usage_sets"]:
        command += ["--set", value]
    command += ["--usage", case["usage"]]
    if threads:
        command += ["--threads", str(threads)]
    proc = subprocess.run(command, capture_output=True, text=True, timeout=600, check=False)
    assert proc.returncode == 0, proc.stdout + proc.stderr
    summary = json.loads(proc.stdout)
    return {
        "sha256": summary["sha256"],
        "size": [summary["width"], summary["height"]],
        "texels": summary["texels"],
        "rays": summary["rays"],
    }


def main() -> None:
    parser = argparse.ArgumentParser(description="Writes tests/bake/goldens.json.")
    parser.add_argument("--write", type=Path, required=True, metavar="EXE")
    exe: Path = parser.parse_args().write
    goldens = {}
    for name, case in load(CASES).items():
        one = bake(exe, case, threads=1)
        if bake(exe, case) != one:
            raise SystemExit(f"{name}: the result depends on the threads; nothing written")
        goldens[name] = one
    text = json.dumps(goldens, indent=2) + "\n"
    GOLDENS.write_text(text, encoding="utf-8", newline="\n")
    print(f"{len(goldens)} cases written to {GOLDENS}")


if __name__ == "__main__":
    main()
