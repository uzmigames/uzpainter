"""Every blend mode has a kernel, and the hardware arithmetic tables equal the GPU's."""

from __future__ import annotations

from pathlib import Path

import pytest

from tests.evaluator.native_case import run_case

# ── Native cases ─────────────────────────────────────────────────────────────


def test_every_documented_mode_has_a_kernel(evaluator_tests: Path) -> None:
    """2.2: every BlendingMode but PassThrough (a group placement) has a kernel; Tint evaluates."""
    passed, _ = run_case(evaluator_tests, "arith")
    assert "every documented BlendingMode but PassThrough has a kernel (31 of 32)" in passed
    passed, _ = run_case(evaluator_tests, "order")
    assert "a non-separable blend mode (Tint) evaluates" in passed


def test_hardware_arithmetic_tables_equal_the_gpu(evaluator_tests: Path, tmp_path: Path) -> None:
    """2.1, 2.2: the embedded reciprocal, square root and reciprocal square root tables equal the
    recording GPU on every float32 of their domains, and hw::Rcp/Sqrt/Rsqrt equal it on edge values
    and 2^20 bit patterns over every exponent (owner's machine: the RTX 4090 the goldens were
    recorded on)."""
    passed, output = run_case(evaluator_tests, "fp-hardware", str(tmp_path), needs_gpu=True)
    if "RTX 4090" not in output:
        pytest.skip("the hardware tables describe the RTX 4090 the Tier 0 goldens were recorded on")
    assert {
        "every measured result lies within -2 and +1 units in the last place of the correctly "
        "rounded one",
        "the embedded rcp table equals the GPU on every entry of its domain (8388608)",
        "the embedded sqrt table equals the GPU on every entry of its domain (16777216)",
        "the embedded rsqrt table equals the GPU on every entry of its domain (16777216)",
    } <= passed
    assert any(p.startswith("hw::Rcp, hw::Sqrt and hw::Rsqrt equal the GPU") for p in passed)
