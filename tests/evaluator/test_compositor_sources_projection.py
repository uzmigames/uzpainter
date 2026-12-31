"""Sources and projection in the compositor: fixed values, and the GPU filter and tables."""

from __future__ import annotations

from pathlib import Path

import pytest

from tests.evaluator.native_case import run_case

# ── Native cases ─────────────────────────────────────────────────────────────


def test_sources_on_the_cpu(evaluator_tests: Path) -> None:
    """2.1-2.4, 3.5: fill sources on every channel format, the UV transform, filters and wrap
    modes, LAY-13 bindings, explicit failures and the resolution in the cache keys."""
    passed, _ = run_case(evaluator_tests, "sources")
    for bits, kind, formats in (
        ("16", "colour", "three-channel format"),
        ("8", "colour", "three-channel format"),
        ("16", "grey", "channel format"),
    ):
        for name in ("BilinearHQ", "BilinearSharp", "Nearest"):
            assert (
                f"a 1:1 {bits}-bit {kind} bitmap under {name} stores each code as a linear value "
                f"with the write rule of every {formats}"
            ) in passed
    # A colour bitmap on a one-channel tile: P20-A's grey texture, else refused (decision 218).
    assert {
        "a colour bitmap on an L8 or L16F channel is read as the binary16 of its texels' mean "
        "(decision 218)",
        "a colour bitmap on a one-channel tile outside P20-A (another format, 16-bit, Nearest, "
        "minified) fails with unsupported_source naming item 2.9 (decision 218)",
    } <= set(passed)
    # A bitmap on the Normal channel: P20-A's import, filter and 16-bit code (decision 226).
    assert {
        "an 8-bit colour bitmap on the Normal channel is imported, filtered and written as 16-bit "
        "codes as P20-A records (decision 226)",
        "a 16-bit grey bitmap on the Normal channel fails with unsupported_source naming item 2.9 "
        "(decision 226)",
    } <= set(passed)
    # Only the recorded Normal-channel uses evaluate; a grey bitmap is refused (decision 249).
    assert {
        "on the Normal channel, an 8- or 16-bit colour bitmap whose blue codes are all 127 or "
        "above keeps its codes, green inverted, at 1:1 and under Nearest, also on RGB16 and in a "
        "DirectX project (decision 249)",
        "on the Normal channel, a grey bitmap at any sampling, a 16-bit bitmap resampled by a "
        "bilinear filter, any bilinear minification, an 8-bit magnification other than P20-A's "
        "(another factor, transform, wrap mode, channel format or convention) and a blue code "
        "below 127 at 1:1 or under Nearest fail with unsupported_source naming item 2.9 (decision "
        "249)",
    } <= set(passed)
    # 8-bit sRGB magnification and 1:1: one probe of the sRGB8 texture unit (decision 224).
    assert (
        "one sRGB8 probe of the texture unit's sums (magnification and 1:1) equals decision 209's "
        "single-probe rule on two- and four-tap probes over every code pair"
    ) in passed
    assert {
        "the Fill projection matches the bitmap to the UV tile (a 1:1 copy)",
        "Nearest: a whole-texel offset with Repeat moves the bitmap towards +u and +v, wrapping",
        "BilinearHQ: a whole-texel offset with Repeat moves the bitmap towards +u and +v, wrapping",
        "Nearest at scale 0.5 magnifies the centre of the bitmap by two",
        "BilinearHQ half a texel off weighs both texels 128/256 through the GPU's linear filter "
        "and stores it with the write rule",
        "the bilinear filter aligns the weighed texels to the largest one's exponent with 28 bits "
        "(the resample-uv near-tie rounds down; a 256/256 texel is unchanged)",
        "RepeatNone leaves the texels outside the UV square to the value below the fill",
        "RepeatHorizontally wraps along u and leaves the texels outside [0, 1) in v uncovered",
        "Nearest with a 90 degree rotation turns the bitmap a quarter turn about the UV centre",
        "bilinear minification at rotations 0, 90, 180 and 270 evaluates through the texture unit",
        "bilinear minification at a rotation that is not a multiple of 90 degrees fails with "
        "unsupported_source (release gap)",
        "bilinear minification of a bitmap that is not square fails with unsupported_source "
        "(release gap)",
        "Nearest evaluates at any scale",
        "a physical-size scale mode fails with unsupported_source",
        "an OCIO project without the reference program's shipped config fails with "
        "unsupported_source",
        "under the reference program's OCIO config a uniform evaluates and a Raw bitmap on "
        "an RGB16 channel "
        "fails with unsupported_source",
        "a UV projection on a non-power-of-two set fails with unsupported_source",
        "bytes that are not a PNG fail to decode with unsupported_source",
        "a resource whose bytes do not hash to its key is unavailable",
        "two fills binding different bytes under the alias M_piping each evaluate to their own "
        "bytes (LAY-13)",
        "after a resolution change the same evaluator re-evaluates every tile at the new size (no "
        "stale cache hit)",
        "on an sRGB8 channel the double-precision and the GPU's float32 sRGB decode store the "
        "same code for each of the 65 536 16-bit codes",
        "the sRGB8 decode of each 8-bit code stores the code itself",
        "a bitmap in Working or Legacy Linear is read as in Raw, in Legacy sRGB as in sRGB",
        "an sRGB bitmap on a channel that is not sRGB8, an 8-bit sRGB bitmap minified by a "
        "bilinear filter that reads its mip levels, and an unknown bitmap colour space fail with "
        "unsupported_source",
        "Nearest at a tie takes the right texel across and the upper texel down the rows",
        # phase1.15_compositor-colour-fits item 2.8 (decision 208): an L8 material channel.
        "a grey 8- or 16-bit sRGB bitmap at 1:1 on an L8 BaseColor, Specular or Emissive stores "
        "the reference program's codes of export-l8-material (the IEC rounding but one "
        "code lower at 13 8-bit "
        "and 10 16-bit codes)",
        "an sRGB bitmap on an L8 material channel that is colour or resampled, and on another "
        "channel or format that is not sRGB8, fails with unsupported_source (not recorded, "
        "decision 208; the reference program's refusal on a user channel, decision 174)",
    } <= passed
    # phase1.15_compositor-colour-fits items 2.2 and 2.5 (decisions 174, 203): sRGB bitmaps of
    # every kind, 1:1, magnified and under Nearest; 16-bit ones minified.
    for kind in ("16-bit colour", "8-bit colour", "16-bit grey", "8-bit grey"):
        assert (
            f"a {kind} sRGB bitmap at 1:1 stores the sRGB8 code of the sRGB decode of each code"
        ) in passed
        minified = (
            (("BilinearHQ", "2.000000"), ("BilinearSharp", "4.000000"))
            if kind.startswith("16-bit")
            else ()
        )
        for name, scale in (
            ("BilinearHQ", "1.000000"),
            ("BilinearHQ", "0.500000"),
            ("Nearest", "0.500000"),
            ("Nearest", "2.000000"),
            *minified,
        ):
            assert (
                f"a {kind} sRGB bitmap under {name} at scale {scale} stores the sRGB8 code of its "
                "projected decoded texels"
            ) in passed


def test_order_case_stores_bitmaps_on_srgb8(evaluator_tests: Path) -> None:
    """2.2: a 1:1 16-bit bitmap on an sRGB8 channel is stored through the sRGB8 conversion."""
    passed, _ = run_case(evaluator_tests, "order")
    assert (
        "a 1:1 16-bit bitmap on sRGB8 stores each code as a linear value through the sRGB8 "
        "conversion"
    ) in passed


def test_projection_kernel_equals_cpu(evaluator_tests: Path, tmp_path: Path) -> None:
    """2.4: the projection kernel equals the CPU reference bit for bit on random stacks (every
    filter, wrap mode, transform, 8/16-bit grey and colour bitmap, nine formats, two tiles), and
    on sRGB bitmaps decoded to float32 texels on an sRGB8 channel (decision 174), 16-bit ones
    minified too (decision 203), 8-bit ones minified on level 0 as sRGB8 textures (decision 219),
    on an L8 BaseColor, Specular and Emissive (decision 208), a colour bitmap's grey texture on
    L8 and L16F (decision 218), and an 8-bit colour bitmap magnified on Normal as P20-A records
    it, a rotated one and a grey one refused on both (decisions 226 and 249)."""
    passed, _ = run_case(evaluator_tests, "projection-gpu-vs-cpu", str(tmp_path), needs_gpu=True)
    assert any(p.startswith("every random projection stack") for p in passed)
    assert any(p.startswith("every random minifying projection stack") for p in passed)
    assert any(p.startswith("every random sRGB projection stack") for p in passed)
    assert any(p.startswith("every random minifying 16-bit sRGB projection stack") for p in passed)
    assert any(
        p.startswith("every random level-0 minifying 8-bit sRGB projection stack") for p in passed
    )
    assert any(
        p.startswith("a grey 8- and 16-bit sRGB bitmap at 1:1 on an L8 BaseColor, Specular and")
        for p in passed
    )
    assert any(
        p.startswith("a colour 8-bit bitmap magnified on an L8 and an L16F channel evaluates to")
        for p in passed
    )
    assert any(
        p.startswith("an 8-bit colour bitmap magnified on the Normal channel evaluates to")
        for p in passed
    )
    assert (
        "a rotated 8-bit colour bitmap and a grey bitmap on the Normal channel fail with "
        "unsupported_source on the GPU as on the CPU (decision 249)"
    ) in passed
    assert (
        "GPU: after a resolution change the same evaluator re-evaluates at the new size" in passed
    )
    assert {
        "GPU: after a legacy evaluation an OCIO evaluation of an sRGB bitmap at scale 2 fails as "
        "on a fresh evaluator (no stale cache hit)",
        "GPU: after a legacy evaluation an OCIO evaluation of a Raw bitmap at 1:1 stores the OCIO "
        "codes of a fresh evaluator, not the legacy ones",
    } <= passed


def test_bilinear_filter_equals_the_gpu(evaluator_tests: Path, tmp_path: Path) -> None:
    """2.1: `BilinearFilter` (projection_uv.h) is the GPU's linear filter of float32 texels,
    measured at every 8-bit weight pair on 64 taps and four channels (16 777 216 samples, operands
    beside 1.0 and 0 included), and the GPU rounds the `resample-uv` near-tie down as the reference
    program does."""
    passed, output = run_case(evaluator_tests, "bilinear-hardware", str(tmp_path), needs_gpu=True)
    if "RTX 4090" not in output:
        pytest.skip("the bilinear filter was measured on the recording GPU (RTX 4090)")
    assert any(
        p.startswith("the GPU's linear filter of float32 texels equals BilinearFilter")
        for p in passed
    )
    assert (
        "the GPU's linear filter of float32 texels rounds the resample-uv near-tie down" in passed
    )


def test_srgb8_tables_equal_the_recording_gpu(evaluator_tests: Path, tmp_path: Path) -> None:
    """2.2: the sRGB8 decode and store tables of `arith.h` are the conversions of the GPU the
    goldens were recorded on (re-measured here: owner's RTX 4090)."""
    passed, output = run_case(evaluator_tests, "srgb8-hardware", str(tmp_path), needs_gpu=True)
    if "RTX 4090" not in output:
        pytest.skip("the sRGB8 tables were measured on the recording GPU (RTX 4090)")
    assert {
        "the GPU's sRGB8 decode equals the operand table of every code",
        "the smallest float32 of every sRGB8 code on the GPU equals the store thresholds",
    } <= passed
    assert any(p.startswith("the GPU's sRGB8 encode equals Srgb8Store") for p in passed)
