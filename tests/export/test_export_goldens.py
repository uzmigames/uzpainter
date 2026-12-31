"""The export's expected values: the files this program writes, kept as SHA-256 per file.

`golden_cases.py` builds the cases by formula: every stored format through every file format, and
the padding modes. `goldens.json` holds, per case, the files written with the SHA-256 of their
bytes and of their decoded values. CPU only.

A golden states what the program did when it was recorded, not that this is right: a difference is
either a bug or a change made on purpose. After a change made on purpose, record again and read the
diff of goldens.json before committing it (PowerShell; `-k` narrows it to some cases):

    $env:UZP_WRITE_GOLDENS = "1"
    python -m pytest tests/export/test_export_goldens.py -k write_goldens
    $env:UZP_WRITE_GOLDENS = $null

A case is recorded only when two processes write the same files.
"""

from __future__ import annotations

import json
import os
from pathlib import Path
from typing import Any

import pytest

from tests.export.golden_cases import CASES, exported

GOLDENS = Path(__file__).with_name("goldens.json")
WRITE = os.environ.get("UZP_WRITE_GOLDENS") == "1"


def load() -> dict[str, Any]:
    goldens: dict[str, Any] = json.loads(GOLDENS.read_text(encoding="utf-8"))
    return goldens


def test_every_case_has_its_golden() -> None:
    if WRITE:
        pytest.skip("UZP_WRITE_GOLDENS=1: the goldens are being recorded")
    assert sorted(load()) == sorted(CASES)


@pytest.mark.parametrize("name", sorted(CASES))
def test_export_equals_its_golden(export_tests: Path, tmp_path: Path, name: str) -> None:
    """A failure leaves the files in the test's folder."""
    if WRITE:
        pytest.skip("UZP_WRITE_GOLDENS=1: the goldens are being recorded")
    assert exported(export_tests, CASES[name], tmp_path) == load()[name]


@pytest.mark.skipif(not WRITE, reason="records the goldens, only under UZP_WRITE_GOLDENS=1")
@pytest.mark.parametrize("name", sorted(CASES))
def test_write_goldens(export_tests: Path, tmp_path: Path, name: str) -> None:
    folders = [tmp_path / run for run in ("first", "second")]
    for folder in folders:
        folder.mkdir()
    first, second = (exported(export_tests, CASES[name], folder) for folder in folders)
    assert first == second, f"{name}: two runs differ; nothing was recorded"
    goldens = load() if GOLDENS.is_file() else {}
    goldens[name] = first
    kept = {case: goldens[case] for case in sorted(goldens) if case in CASES}
    GOLDENS.write_text(json.dumps(kept, indent=1) + "\n", encoding="utf-8", newline="\n")
