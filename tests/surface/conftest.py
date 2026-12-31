"""`uzp-surface-tests.exe`, the surface verbs of UzPainter.exe alone (`src/surface/SURFACE.md`)."""

from __future__ import annotations

import shutil
import subprocess
from pathlib import Path

import pytest

from tools.program import EXE

REPO_ROOT = Path(__file__).resolve().parents[2]


@pytest.fixture(scope="session")
def surface_exe(tmp_path_factory: pytest.TempPathFactory) -> Path:
    zig = shutil.which("zig")
    if zig is None:
        pytest.skip("zig is not on PATH; the surface commands cannot be built")
    prefix = tmp_path_factory.mktemp("surface")
    build = subprocess.run(
        [zig, "build", "surface-tests", "-j4", "--prefix", str(prefix)],
        cwd=REPO_ROOT,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=3600,
        check=False,
    )
    assert build.returncode == 0, build.stdout + build.stderr
    return prefix / "bin" / f"uzp-surface-tests{EXE}"
