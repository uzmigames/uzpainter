"""Blend rules of the hue modes and the trigonometric tables behind them, CPU and GPU."""

from __future__ import annotations

from pathlib import Path

import pytest

from tests.evaluator.native_case import run_case


def test_glsl_arcsine_and_trig_index(evaluator_tests: Path) -> None:
    """2.2: hw::Asin equals the recording GPU's GLSL asin on measured inputs (edges, the 0.57
    branch point and values over [0, 1]), and the sine and cosine tables index [0, pi/2] with
    2^23 fixed-point turns."""
    passed, _ = run_case(evaluator_tests, "arith")
    assert "hw::Asin equals the recording GPU's GLSL asin on 48 measured inputs" in passed
    assert "the sine and cosine tables cover [0, float32(pi / 2)] with 2^23 entries" in passed


def test_component_hue_rules(evaluator_tests: Path) -> None:
    """2.1, 2.4: the fitted hue of Tint, Saturation, Color and Value takes red for a grey source
    and keeps a hue wrapped to 1 unreduced (its Tier 0 sweeps, `blend-component` and
    `blend-component-hue`, run in `test_compositor_blend_kernels.py`)."""
    passed, _ = run_case(evaluator_tests, "arith")
    assert "the component hue: grey is red, a hue wrapped to 1 is not reduced" in passed


def test_trig_tables_equal_the_gpu(evaluator_tests: Path, tmp_path: Path) -> None:
    """2.2, 2.4: the embedded sine and cosine tables equal the GPU on every index of their domain,
    every measured input lies at its own index, and hw::Sin/Cos equal the GPU on 2^20 inputs."""
    passed, output = run_case(evaluator_tests, "trig-hardware", str(tmp_path), needs_gpu=True)
    if "RTX 4090" not in output:
        pytest.skip("the sine and cosine tables describe the RTX 4090 the goldens were recorded on")
    assert {
        "every measured input lies at its table index (8388608)",
        "the embedded sin table equals the GPU on every entry of its domain (8388608)",
        "the embedded cos table equals the GPU on every entry of its domain (8388608)",
    } <= passed
    assert any(p.startswith("hw::Sin and hw::Cos equal the GPU") for p in passed)
