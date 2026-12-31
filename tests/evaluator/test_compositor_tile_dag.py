"""The compositor's tile graph: arithmetic, templates, evaluation order, cache, admission.

Every native case runs `uzp-evaluator-tests.exe` (`tests/evaluator/evaluator_test.cpp`, `zig build
evaluator-tests`). The CPU cases run anywhere; the GPU cases skip under `UZP_NO_GPU=1` or when the
executable reports no DX12 adapter (exit code 77). The values of whole images are in
`test_goldens.py`.
"""

from __future__ import annotations

import json
import re
import struct
from pathlib import Path

import pytest

from tests.evaluator.native_case import TEMPLATES_DIR, run_case

FORMATS = {"sRGB8", "L8", "RGB8", "L16", "RGB16", "L16F", "RGB16F", "L32F", "RGB32F"}

# Export map name (documentMap/<name>) -> ChannelType of the stack channel it exports.
EXPORT_CHANNELS = {
    "basecolor": "BaseColor",
    "height": "Height",
    "metallic": "BaseMetalness",
    "normal": "Normal",
    "roughness": "SpecularRoughness",
    "emissive": "EmissionColor",
    "opacity": "Opacity",
    "glossiness": "Glossiness",
    "specular": "Specular",
    "diffuse": "Diffuse",
    "specularlevel": "Specularlevel",
    "anisotropyangle": "Anisotropyangle",
    "anisotropylevel": "SpecularRoughnessAnisotropy",
    "scattering": "SubsurfaceRadiusScale",
    "transmissive": "Transmissive",
    "ambientocclusion": "AO",
    "displacement": "Displacement",
    "blendingmask": "BlendingMask",
    "ior": "Ior",
    "reflection": "Reflection",
    **{f"user{i}": f"User{i}" for i in range(8)},
}


# ── Native CPU cases (hosted CI and local) ───────────────────────────────────


def test_arithmetic_rules(evaluator_tests: Path) -> None:
    """2.5: the scalar rules the kernels and the CPU reference share (write rule ties down,
    half toward zero, sRGB tables, fused multiply-add, the isolated composite)."""
    passed, _ = run_case(evaluator_tests, "arith")
    assert {
        "0.5 writes code 32767 on 16 bits (ties down)",
        "every 16-bit code reads as float32(code / 65535) and writes back to itself",
        "127/255 rounds toward zero to the half below (0x37F7)",
        "every finite half converts to float and back to its own bits",
        "every sRGB8 code decodes and encodes back to itself",
        "an sRGB8 store writes the last code whose threshold the value reaches",
        "Fma is the float32 rounding of the exact product plus addend",
        "Normal over an opaque backdrop is a (1 - alpha) + r alpha",
        "Multiply over a transparent backdrop passes the source through",
        "the 32-bit float store re-composites over the base",
    } <= passed


def test_template_library(evaluator_tests: Path) -> None:
    """2.6: the 27 project templates and the channel defaults load; base values resolve through
    the template, then the defaults, and fail explicitly otherwise."""
    passed, _ = run_case(evaluator_tests, "templates")
    assert {
        "the template library loads",
        "27 project templates: 26 shipped templates and the default",
        "the default template has five channels (BaseColor, BaseMetalness, Height, Normal, "
        "SpecularRoughness)",
        "an added user channel starts from the channel default 1.0",
        "an unknown template is refused",
        "a channel without an observed base value is refused explicitly",
    } <= passed


def test_evaluation_order_on_the_cpu(evaluator_tests: Path) -> None:
    """2.4, 3.3 (unit half), 3.4 (unit half): bottom-up order with asymmetric blends on every
    tested format, visibility and Disable, groups from a transparent start, PassThrough,
    instances, 1:1 bitmaps, a non-separable mode and explicit failures."""
    passed, _ = run_case(evaluator_tests, "order")
    for fmt in ("RGB16", "L16", "RGB32F"):
        assert (
            f"{fmt}: the stack equals the bottom-up model (base, A Normal, B Subtract 0.8)"
        ) in passed
        assert f"{fmt}: the two orders differ (the blend is asymmetric)" in passed
        assert (
            f"{fmt}: a Normal group composites its children from a transparent start, "
            "quantised per child, then blends at its opacity"
        ) in passed
    assert {
        "Disable applies to one channel only: the L16 channel still receives B",
        "an empty stack evaluates to the base constant without a tile",
        "a group with default blending behaves as Normal at opacity 1",
        "a PassThrough group composites its children onto the stack below it and mixes by its "
        "opacity",
        "an instance layer evaluates its source layer in its own position",
        "a 1:1 bitmap on RGB16 copies every code exactly",
        "an empty paint layer preserves the template base without a blend",
        "an empty paint layer preserves the underlying RGB16, L16 and RGB32F channels",
        "a paint layer with plane content fails with unsupported_node",
        "a non-separable blend mode (Tint) evaluates",
        "a bitmap without bytes fails with missing_resource",
    } <= passed


def test_cache_and_invalidation(evaluator_tests: Path) -> None:
    """3.5: a ten-layer stack over two tiles and two channels; one layer's opacity changes on one
    channel in a new revision: that channel re-evaluates only the layers above the edit, the
    other channel is served from the cache, and the partial result equals a fresh evaluation."""
    passed, _ = run_case(evaluator_tests, "cache")
    assert {
        "first evaluation: two tiles, ten blends and the read-out over the base each, the bitmap "
        "uploaded per tile, no hit",
        "the same revision again: both tiles served from the cache, nothing computed",
        "the edited channel re-evaluates only the layers above the edit: per tile the read-out "
        "and the five prefixes above miss, the prefix below the edit hits, five blends and the "
        "read-out run, nothing is uploaded",
        "the other channel's tiles keep their subtree hash and are served from the cache",
        "the partially re-evaluated result equals a fresh evaluation bit for bit",
    } <= passed


def test_admission(evaluator_tests: Path) -> None:
    """3.6: three 4096^2 sets under a budget that holds one set's live tiles evaluate in sequence
    with LRU eviction and never exceed the budget; a set above the budget is refused at creation."""
    passed, _ = run_case(evaluator_tests, "admission")
    assert {
        "every channel of the three 4096^2 sets evaluates under a budget that holds one set",
        "the store never held more than the budget",
        "the second and third sets evicted least recently used tiles of the earlier ones",
        "an 8192^2 set is refused at creation with texture_set_over_budget",
        "the evaluator refuses a set above the budget",
    } <= passed


# ── Native GPU cases (owner's machine) ───────────────────────────────────────


@pytest.mark.parametrize("mode", ["normal", "fatal-drained", "fatal-stalled", "stop-first"])
def test_evaluator_gpu_resources_follow_engine_lifetime(
    evaluator_tests: Path, tmp_path: Path, mode: str
) -> None:
    """GPU state is released or retained with its engine even after fatal or stopped cleanup."""
    passed, output = run_case(
        evaluator_tests,
        f"evaluator-lifetime-{mode}",
        str(tmp_path),
        needs_gpu=True,
    )
    assert "the evaluator owns real GPU allocations" in passed, output
    if mode == "fatal-stalled":
        assert "engine destruction preserves stalled evaluator resources" in passed, output
    else:
        assert "engine destruction leaves no evaluator GPU allocation" in passed, output


def test_gpu_equals_cpu_on_random_stacks(evaluator_tests: Path, tmp_path: Path) -> None:
    """2.5: the generated kernels, dispatched through the engine thread, give the same bytes as
    the CPU reference on random stacks over every channel format."""
    passed, _ = run_case(evaluator_tests, "gpu-vs-cpu", str(tmp_path))
    assert any(p.startswith("every random stack evaluates to the same bytes") for p in passed)


def test_kernel_sweep_gpu_equals_cpu(evaluator_tests: Path, tmp_path: Path) -> None:
    """2.5: every blend mode x channel format over dense value sweeps, with and without the
    coverage plane: GPU kernels equal the CPU reference bit for bit."""
    passed, _ = run_case(evaluator_tests, "kernel-sweep", str(tmp_path))
    assert any(p.startswith("every blend mode x channel format") for p in passed)


# ── Template files (structure, no oracle) ────────────────────────────────────


def template_paths() -> list[Path]:
    return sorted(TEMPLATES_DIR.glob("*.json"))


@pytest.mark.parametrize("path", template_paths(), ids=lambda p: p.stem)
def test_template_file_structure(path: Path) -> None:
    """2.6: every template names its id, kind and channels; every channel a documented format
    (project templates), a three-component float32 base in [0, 1] and a provenance record."""
    document = json.loads(path.read_text(encoding="utf-8"))
    assert document["schema"] == "uzpainter/template/1"
    assert document["id"] == path.stem
    assert document["kind"] in {"project", "channel-defaults"}
    assert document["provenance"]["author"] == "UzmiGames"
    # A channel default may repeat its type with distinct formats (decision 204) or colour
    # managements (decision 422).
    types = [(c["type"], c.get("format"), c.get("colour_management")) for c in document["channels"]]
    assert len(types) == len(set(types)), "a channel type repeats"
    for kind, fmt, _ in types:
        assert fmt is not None or [t for t, *_ in types].count(kind) == 1, "a channel type repeats"
    for channel in document["channels"]:
        if document["kind"] == "project":
            assert channel["format"] in FORMATS
        else:  # a channel default applies to any format, or to the one it names
            assert channel.get("format", "sRGB8") in FORMATS
        base = channel["base"]
        assert len(base) == 3 and all(0.0 <= v <= 1.0 for v in base)
        for v in base:
            assert struct.unpack("<f", struct.pack("<f", v))[0] == v, "base values are float32"
        provenance = channel["base_provenance"]
        assert provenance["kind"] in {"observed", "fitted", "inferred", "unobserved"}
        if provenance["kind"] in {"observed", "inferred"}:
            assert re.fullmatch(r"[0-9a-f]{64}", provenance["record_sha256"])
            assert provenance["golden_id"].startswith("tier0/")
        if provenance["kind"] == "fitted":
            assert provenance["semantics"]
    if document["kind"] == "project" and path.stem != "default":
        assert document["painter_template"].endswith(".spt")


# ── Stack construction from an instruction sequence ─────────────────────────


# Channels whose bitmap sources the reference program 12.1.5 reports in the Data colour space when
# the steps set none (the recorded `get_source` readbacks of the current envelope).
DATA_CHANNELS = frozenset(
    {"AO", "BaseMetalness", "SpecularRoughness", *(f"User{i}" for i in range(10))}
)
