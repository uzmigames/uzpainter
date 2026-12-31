"""Shared fixture of the export tests: `uzp-export-tests.exe` (`tests/export/export_test.cpp`),
built once per test session with `zig build export-tests` into a temporary prefix. A Debug build,
or the one `UZP_TEST_OPTIMIZE` names: what a release does with undefined behaviour, Debug does not
show (`UZP_TEST_OPTIMIZE=ReleaseFast`)."""

from __future__ import annotations

import os
import shutil
import subprocess
from pathlib import Path

import pytest

from tools.program import EXE

REPO_ROOT = Path(__file__).resolve().parents[2]


@pytest.fixture(scope="session")
def export_tests(tmp_path_factory: pytest.TempPathFactory) -> Path:
    """`uzp-export-tests.exe` of a fresh `zig build export-tests` install."""
    zig = shutil.which("zig")
    if zig is None:
        pytest.skip("zig is not on PATH; uzp-export-tests.exe cannot be built")
    prefix = tmp_path_factory.mktemp("export-tests")
    optimize = os.environ.get("UZP_TEST_OPTIMIZE")
    options = [f"-Doptimize={optimize}"] if optimize else []
    build = subprocess.run(
        [zig, "build", "export-tests", "-j4", *options, "--prefix", str(prefix)],
        cwd=REPO_ROOT,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=3600,
        check=False,
    )
    assert build.returncode == 0, build.stdout + build.stderr
    return prefix / "bin" / f"uzp-export-tests{EXE}"
