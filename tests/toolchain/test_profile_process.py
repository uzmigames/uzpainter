"""`tools/profile_process.py`: a program's time by function and its peak memory."""

from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

import pytest

REPO = Path(__file__).resolve().parents[2]
BUSY = """
import time
held = bytearray(200 << 20)
end = time.time() + 2.5
while time.time() < end:
    sorted(range(50000), key=lambda v: -v)
raise SystemExit(3)
"""


@pytest.mark.skipif(sys.platform != "win32", reason="reads Windows threads")
def test_a_program_is_measured_and_its_exit_code_kept(tmp_path: Path) -> None:
    """The program's own exit code comes back; its memory and its functions are in the report."""
    out = tmp_path / "profile.json"
    python: str = sys._base_executable  # type: ignore[attr-defined]
    ran = subprocess.run(
        [
            sys.executable,
            "-m",
            "tools.profile_process",
            "--every",
            "0.1",
            "--out",
            str(out),
            "--",
            python,
            "-c",
            BUSY,
        ],
        cwd=REPO,
        capture_output=True,
        text=True,
        timeout=60,
    )
    assert ran.returncode == 3, ran.stderr
    report = json.loads(out.read_text(encoding="utf-8"))
    assert report["exit_code"] == 3
    assert report["peak_mb"] >= 200
    assert report["samples"] >= 3
    assert report["under"]["Py_RunMain"] > 0.5
    assert max(report["own"].values()) <= 1.0
