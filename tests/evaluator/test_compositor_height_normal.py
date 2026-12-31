"""Height to normal in the compositor: fixed values on the CPU, and the GPU equal to them."""

from __future__ import annotations

from pathlib import Path

from tests.evaluator.native_case import run_case

# ── Native cases ─────────────────────────────────────────────────────────────


def test_height_normal_on_the_cpu(evaluator_tests: Path) -> None:
    """2.2-2.4, 3.3, 3.4: the stencils and the combination, z as 100 / W, the GPU's Vulkan acos,
    the Normal channel at partial coverage, the mesh map as F, the float32 read-out before the
    write rule, the Normal-channel import (green inverted, both conventions), the EXP-09 tags (a
    combined normal carries `combined` and its relief round, which follows the Height content and
    the method; the geometry-only pass-through carries `geometry_only`), the flat cases and the
    explicit failures of what is not recorded."""
    passed, _ = run_case(evaluator_tests, "height-normal")
    assert {
        "a flat height and an empty Normal channel give the flat normal (32767, 32767, 65535) in "
        "both methods and conventions",
        "Sharp: (h(-1,0) - h(0,0), h(0,0) - h(0,-1), 0.390625)",
        "Smooth (Sobel): ((1,2,1) left - right, bottom - top, 3.125)",
        "a combined normal is tagged `combined` with its relief round (revision, Height read-out "
        "hash, method)",
        "the relief round follows the Height content and the method, not the other channels",
        "the Normal channel stores an imported normal map as (r, 65535 - g, b) / 65535, half "
        "toward zero",
        "a DirectX project's Normal channel stores an imported normal map as an OpenGL project "
        "does",
        "z is a UV-space gradient: 100 / W (Sharp) and 800 / W (Sobel)",
        "hw::Acos equals the recording GPU's Vulkan acos on 48 measured inputs",
        "a Normal layer at opacity 1/2 is composited over the flat colour (0.5, 0.5, 1)",
        "a mesh map declared in the other convention fails with unsupported_source (not recorded)",
        "the geometry-only pass-through is the Normal mesh map's codes (8 and 16 bits), green "
        "inverted across conventions, tagged `geometry_only` without a relief round",
    } <= passed
    assert any(p.startswith("the Height read-out before the write rule") for p in passed)
    assert any(p.startswith("unrecorded cases fail explicitly") for p in passed)
    assert any(p.startswith("the Normal channel at coverage 0 is flat") for p in passed)
    assert any(p.startswith("a bound Normal mesh map is F of the combination") for p in passed)
    assert any(
        p.startswith("a DirectX project's Normal channel other than one bitmap") for p in passed
    )
    assert any(p.startswith("a 512 set evaluates") for p in passed)
    # Decisions 400 and 402: the 4096 scale, the recorded 16x Height magnification at 4096, the
    # refusal of the others and the mesh map's z floor.
    assert "z at 4096 is 100 / 4096 (Sharp)" in passed
    assert any(p.startswith("a 4096 set evaluates with Sharp") for p in passed)
    assert any(
        p.startswith(
            "Height magnification: 16x on a 256 set and the recorded 16x on a 4096 set evaluate"
        )
        for p in passed
    )
    assert any(p.startswith("a Normal mesh map with z <= 0 decodes with z floored") for p in passed)


def test_height_normal_gpu_equals_cpu(evaluator_tests: Path, tmp_path: Path) -> None:
    """2.2, 2.4: the virtual normal kernel across tile edges, the raw float32 read-out on every
    channel format and whole evaluations equal the CPU reference bit for bit."""
    passed, _ = run_case(evaluator_tests, "height-normal-gpu-vs-cpu", str(tmp_path), needs_gpu=True)
    assert any(p.startswith("the virtual normal kernel equals the CPU reference") for p in passed)
    assert any(p.startswith("the float32 read-out (raw blend) equals") for p in passed)
    assert any(p.startswith("Evaluator (GPU) and CpuEvaluator give the same") for p in passed)
