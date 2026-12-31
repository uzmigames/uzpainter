"""The compositor's expected values: what this program computes, kept as SHA-256 per raster.

Each file of `tests/fixtures/evaluator/cases/` is one case: `about` says what it covers, `spec` is
what the `evaluate` case of `uzp-evaluator-tests.exe` reads (`tests/evaluator/evaluator_test.cpp`),
with its bitmaps in `tests/fixtures/evaluator/images/`. `tests/evaluator/goldens.json` holds, for
every output of every case, the raster's format, size and SHA-256 of its stored bytes, and the
constant of an output that is one. The CPU store and the DX12 store must both give those bytes.

A golden states what the program did when it was recorded, not that this is right: a difference is
either a bug or a change made on purpose. After a change made on purpose, record again and read the
diff of goldens.json before committing it (PowerShell; `-k` narrows it to some cases):

    $env:UZP_WRITE_GOLDENS = "1"
    python -m pytest tests/evaluator/test_goldens.py -k write_goldens
    $env:UZP_WRITE_GOLDENS = $null

A case is recorded only when the CPU and the DX12 store agree on every byte, so recording needs a
DX12 adapter. The goldens were recorded on an RTX 4090, whose division, square root, power and
texture filter the CPU store reproduces with tables (`src/evaluator/hwmath.h`, `texture_unit.h`);
on another adapter the DX12 half has not been tried.

The `evaluate` case has no persistent cache: a test binary has none until it calls `EnableCaches`
(`src/render/disk_cache.h`), which only its `persistent` case does. Every run computes everything.
"""

from __future__ import annotations

import hashlib
import json
import os
import shutil
import subprocess
from pathlib import Path
from typing import Any

import pytest

REPO_ROOT = Path(__file__).resolve().parents[2]
TEMPLATES = REPO_ROOT / "assets" / "templates"
FIXTURES = REPO_ROOT / "tests" / "fixtures" / "evaluator"
GOLDENS = Path(__file__).with_name("goldens.json")
BACKENDS = ("cpu", "gpu")
EXIT_NO_ADAPTER = 77
WRITE = os.environ.get("UZP_WRITE_GOLDENS") == "1"

CASES = sorted(p.stem for p in (FIXTURES / "cases").glob("*.json"))
REFUSALS = sorted(p.stem for p in (FIXTURES / "refusals").glob("*.json"))


def load(path: Path) -> dict[str, Any]:
    document: dict[str, Any] = json.loads(path.read_text(encoding="utf-8"))
    return document


def run(exe: Path, spec: dict[str, Any], backend: str, work: Path) -> tuple[int, str]:
    """Evaluates `spec` into `work/<backend>`; returns the exit code and the output."""
    if backend == "gpu" and os.environ.get("UZP_NO_GPU") == "1":
        pytest.skip("UZP_NO_GPU=1: the DX12 store needs a hardware adapter")
    for resource in spec["resources"]:
        shutil.copyfile(FIXTURES / "images" / resource["png"], work / resource["png"])
    (work / "spec.json").write_text(json.dumps(spec), encoding="utf-8")
    process = subprocess.run(
        [
            str(exe),
            "evaluate",
            str(TEMPLATES),
            str(work / "spec.json"),
            str(work / backend),
            backend,
        ],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=1800,
        check=False,
    )
    output = process.stdout + process.stderr
    if process.returncode == EXIT_NO_ADAPTER:
        pytest.skip(f"no DX12 adapter: {output.strip()}")
    return process.returncode, output


def evaluated(exe: Path, case: str, backend: str, work: Path) -> dict[str, Any]:
    """The golden entry of `case` as `backend` computes it now: per output, what identifies its
    raster. The rasters stay in `work/<backend>`."""
    spec = load(FIXTURES / "cases" / f"{case}.json")["spec"]
    code, output = run(exe, spec, backend, work)
    assert code == 0, output
    entry = {}
    for name, result in sorted(load(work / backend / "result.json")["channels"].items()):
        raster = work / backend / result["file"]
        record = {
            "format": result["format"],
            "size": [result["width"], result["height"], result["channels"]],
            "sha256": hashlib.sha256(raster.read_bytes()).hexdigest(),
        }
        if "constant" in result:
            record["constant"] = result["constant"]
        entry[name] = record
    return entry


def drop_rasters(entry: dict[str, Any], folder: Path) -> None:
    """Removes the rasters of a case that passed: at 4096 px they take 0.5 GB."""
    for name in entry:
        (folder / f"{name}.bin").unlink()


def test_every_case_has_a_golden() -> None:
    """The cases and the goldens name each other, and every output asked for has its golden."""
    if WRITE:
        pytest.skip("UZP_WRITE_GOLDENS=1: the goldens are being recorded")
    goldens = load(GOLDENS)
    assert sorted(goldens) == CASES
    for case in CASES:
        spec = load(FIXTURES / "cases" / f"{case}.json")["spec"]
        assert sorted(goldens[case]) == sorted(spec["outputs"] + spec.get("virtual_outputs", []))


@pytest.mark.parametrize("backend", BACKENDS)
@pytest.mark.parametrize("case", CASES)
def test_golden(evaluator_tests: Path, tmp_path: Path, case: str, backend: str) -> None:
    """Every output of the case equals its golden byte for byte. A failure leaves the rasters in
    the test's folder."""
    if WRITE:
        pytest.skip("UZP_WRITE_GOLDENS=1: the goldens are being recorded")
    golden = load(GOLDENS)[case]
    now = evaluated(evaluator_tests, case, backend, tmp_path)
    different = [name for name in sorted(golden | now) if golden.get(name) != now.get(name)]
    assert not different, (
        f"{case} on the {backend} store: {different} differ from tests/evaluator/goldens.json; "
        f"rasters in {tmp_path / backend}"
    )
    drop_rasters(now, tmp_path / backend)


@pytest.mark.parametrize("case", REFUSALS)
def test_refusal(evaluator_tests: Path, tmp_path: Path, case: str) -> None:
    """What the evaluator does not support fails with its error kind and says what it was; it is
    not evaluated as something near it (`tests/fixtures/evaluator/refusals/`)."""
    refusal = load(FIXTURES / "refusals" / f"{case}.json")
    code, output = run(evaluator_tests, refusal["spec"], "cpu", tmp_path)
    assert code != 0
    assert refusal["error"] in output
    assert refusal["message"] in output


@pytest.mark.skipif(not WRITE, reason="records the goldens, only under UZP_WRITE_GOLDENS=1")
@pytest.mark.parametrize("case", CASES)
def test_write_goldens(evaluator_tests: Path, tmp_path: Path, case: str) -> None:
    """Records `case` into goldens.json, when both stores agree on it."""
    cpu, gpu = (evaluated(evaluator_tests, case, backend, tmp_path) for backend in BACKENDS)
    assert cpu == gpu, f"{case}: the CPU and the DX12 store differ; nothing was recorded"
    goldens = load(GOLDENS) if GOLDENS.is_file() else {}
    goldens[case] = cpu
    blocks = []
    for name in sorted(goldens):
        if name in CASES:  # the golden of a case that is gone goes with it
            rows = [f"  {json.dumps(k)}: {json.dumps(v)}" for k, v in goldens[name].items()]
            blocks.append(f" {json.dumps(name)}: {{\n" + ",\n".join(rows) + "\n }")
    GOLDENS.write_text("{\n" + ",\n".join(blocks) + "\n}\n", encoding="utf-8", newline="\n")
    for backend in BACKENDS:
        drop_rasters(cpu, tmp_path / backend)
