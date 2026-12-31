"""Helpers of the compositor tests: run one case of `uzp-evaluator-tests.exe`
(`tests/evaluator/evaluator_test.cpp`), evaluate a specification with it and read a raster."""

from __future__ import annotations

import json
import os
import subprocess
from pathlib import Path
from typing import Any

import numpy as np
import pytest

TEMPLATES_DIR = Path(__file__).resolve().parents[2] / "assets" / "templates"

EXIT_SKIP = 77
NO_GPU = os.environ.get("UZP_NO_GPU") == "1"
GPU_CASES = frozenset({"gpu-vs-cpu", "kernel-sweep"})


def run_case(exe: Path, case: str, *args: str, needs_gpu: bool = False) -> tuple[set[str], str]:
    """Run one case; return its passed checks and its output. Fails on any failed check."""
    if (case in GPU_CASES or needs_gpu) and NO_GPU:
        pytest.skip(
            f"UZP_NO_GPU=1: `{case}` needs a DX12 hardware adapter; run it locally on the "
            "owner's machine (decision 028)"
        )
    proc = subprocess.run(
        [str(exe), case, str(TEMPLATES_DIR), *args],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=1800,
        check=False,
    )
    output = proc.stdout + proc.stderr
    if proc.returncode == EXIT_SKIP:
        pytest.skip(f"no DX12 adapter for `{case}`: {output.strip()}")
    failed = [line for line in proc.stdout.splitlines() if line.startswith("FAIL ")]
    assert proc.returncode == 0 and not failed, output
    passed = {line[5:] for line in proc.stdout.splitlines() if line.startswith("PASS ")}
    return passed, output


def backends() -> list[str]:
    return ["cpu", "gpu"]


def write16(v: float) -> int:
    """The evaluator's 16-bit UNORM write rule: truncate to 20 fractional bits, nearest, ties
    down."""
    v = min(max(float(np.float32(v)), 0.0), 1.0)
    j = int(v * (1 << 20))
    return (j * 65535 + (1 << 19) - 1) >> 20


def evaluate(exe: Path, spec: dict[str, Any], workdir: Path, backend: str) -> dict[str, Any]:
    """Runs the `evaluate` case on `spec` (written to `workdir/spec.json`); returns result.json."""
    workdir.mkdir(parents=True, exist_ok=True)
    (workdir / "spec.json").write_text(json.dumps(spec), encoding="utf-8")
    out = workdir / f"out-{backend}"
    run_case(
        exe, "evaluate", str(workdir / "spec.json"), str(out), backend, needs_gpu=backend == "gpu"
    )
    result: dict[str, Any] = json.loads((out / "result.json").read_text(encoding="utf-8"))
    result["_dir"] = str(out)
    return result


def raster(result: dict[str, Any], channel: str) -> np.ndarray:
    """The evaluated raster of `channel` as stored values (codes or floats), shape (h, w, c)."""
    entry = result["channels"][channel]
    assert "error" not in entry, entry
    data = (Path(result["_dir"]) / entry["file"]).read_bytes()
    dtype = {(1, "u"): np.uint8, (2, "u"): np.uint16, (2, "f"): np.float16, (4, "f"): np.float32}[
        (entry["bytes_per_channel"], "f" if entry["format"].endswith("F") else "u")
    ]
    shape = (entry["height"], entry["width"], entry["channels"])
    values = np.frombuffer(data, dtype=dtype).reshape(shape)
    return values.astype(np.float64) if entry["format"].endswith("F") else values.astype(np.int64)
