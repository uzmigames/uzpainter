"""The CPU baker still makes what it made: every case of `tests/fixtures/bake/cases.json` against
`goldens.json`, bytes and texel counts (`golden_cases.py` says how to write them again). No GPU."""

from __future__ import annotations

import shutil
import subprocess
from pathlib import Path

import pytest

from tests.bake.golden_cases import CASES, GOLDENS, REPO_ROOT, bake, load
from tools.program import EXE

NAMES = sorted(load(CASES))


@pytest.fixture(scope="session")
def bake_tests(tmp_path_factory: pytest.TempPathFactory) -> Path:
    """`uzp-bake-feasibility-tests.exe` of a fresh `zig build bake-feasibility-tests`."""
    zig = shutil.which("zig")
    if zig is None:
        pytest.skip("zig is not on PATH; uzp-bake-feasibility-tests.exe cannot be built")
    prefix = tmp_path_factory.mktemp("uzp-bake-goldens")
    build = subprocess.run(
        [zig, "build", "bake-feasibility-tests", "--prefix", str(prefix)],
        cwd=REPO_ROOT,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=3600,
        check=False,
    )
    assert build.returncode == 0, build.stdout + build.stderr
    return prefix / "bin" / f"uzp-bake-feasibility-tests{EXE}"


def test_every_case_has_its_value() -> None:
    assert sorted(load(GOLDENS)) == NAMES


@pytest.mark.parametrize("name", NAMES)
def test_bake_equals_its_golden(bake_tests: Path, name: str) -> None:
    assert bake(bake_tests, load(CASES)[name]) == load(GOLDENS)[name]
