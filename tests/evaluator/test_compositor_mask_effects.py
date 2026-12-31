"""Masks and effects in the compositor: fixed values, the CPU equal to the GPU, invalidation."""

from __future__ import annotations

from pathlib import Path

import pytest

from tests.evaluator.native_case import run_case

# ── Native cases ─────────────────────────────────────────────────────────────


def test_masks_and_effects_on_the_cpu(evaluator_tests: Path) -> None:
    """2.1-2.5, 3.6 (unit half): mask stacks, the effect mix, levels, subtraction in masks, the
    16-bit mask precision, disabled masks, geometry masks, group masks, the Height override, the
    base under complementary masks, explicit failures, and the cache shape (an upstream change
    invalidates exactly its dependants)."""
    passed, _ = run_case(evaluator_tests, "masks")
    assert {
        "a mask is its background without effects (White 1, Black 0); a disabled mask counts as 1",
        "a mask fill effect blends with the effect mix a + (r - a) alpha and is stored at 16 bits",
        "subtraction in a mask goes through the Subtract kernel, clamped to [0, 1]",
        "an export that evaluates each layer where its masks are above zero gives the same "
        "samples bit for bit",
        "a layer whose masks are zero on a whole tile is not blended there",
        "a mask levels effect remaps the mask (clamped, gamma through the hardware pow)",
        "a mask is stored at 16 bits on an 8-bit channel",
        "content effects run in list order: fill then levels differs from levels then fill",
        "a levels effect touches only its affected channel",
        "an invisible effect is skipped",
        "a Mesh geometry mask multiplies the mask (inclusion and exclusion lists)",
        "a UVTile geometry mask fails with unsupported_node",
        "a group mask scales the group composite",
        "a group's Height entry is its effective Height blend; a child keeps its own",
        "two fills under complementary masks leave exactly the template base uncovered "
        "(no default bleed)",
        "filter, generator and anchor effects fail with unsupported_node",
        "a PassThrough group with a mask raster evaluates",
    } <= passed


def test_effect_chains_invalidate_only_their_dependants(evaluator_tests: Path) -> None:
    """Design note of the planning review: the DAG's shape is settled by an upstream-change
    invalidation test before mask effects depend on it. A layer's content chain and mask chain are
    graph nodes keyed by chained hashes: changing one mask effect (the upstream node another
    node's output depends on, as an anchor's would be) re-evaluates that mask from the change up
    and the prefixes above the layer, and serves the content chain, the mask below the change and
    the prefixes below from the cache; the result equals a fresh evaluation."""
    passed, _ = run_case(evaluator_tests, "masks")
    assert {
        "an upstream mask-effect change re-evaluates the mask from the change up and the prefixes "
        "above, serving the content chain, the lower mask effects and the prefixes below",
        "an upstream content-effect change re-evaluates the content from the change up, serving "
        "the mask and the lower content effects",
        "the masks of one layer are shared by its channels",
        "every partially re-evaluated result equals a fresh evaluation bit for bit",
    } <= passed


def test_an_export_keeps_only_what_the_next_channel_reads(evaluator_tests: Path) -> None:
    """phase6_faster-export: a one-pass cache releases the contents and accumulators of a tile once
    it is read out, and keeps the masks the layers' other channels read."""
    passed, _ = run_case(evaluator_tests, "masks")
    assert {
        "a one-pass cache gives the same samples bit for bit",
        "a one-pass cache keeps the read-outs and the masks the next channel reads, nothing else",
        "a sweep releases every tile it does not keep",
    } <= passed


def test_masks_and_effects_gpu_equal_cpu(evaluator_tests: Path, tmp_path: Path) -> None:
    """2.1-2.3: random stacks with masks, mask and content effects and levels (gamma through the
    hardware pow) on every channel format: the GPU kernels equal the CPU reference bit for bit."""
    passed, _ = run_case(evaluator_tests, "masks-gpu-vs-cpu", str(tmp_path), needs_gpu=True)
    assert any(p.startswith("every masked stack evaluates to the same bytes") for p in passed)


def test_pow_tables_equal_the_recording_gpu(evaluator_tests: Path, tmp_path: Path) -> None:
    """2.2: the log2 and exp2 tables of `hwmath.h` are the recording GPU's: every entry of the four
    tables, and log2, exp2 and pow on edge values and hashed inputs over every exponent."""
    passed, output = run_case(evaluator_tests, "pow-hardware", str(tmp_path), needs_gpu=True)
    if "RTX 4090" not in output:
        pytest.skip("the log2/exp2 tables were measured on the recording GPU (RTX 4090)")
    assert {
        "the embedded lg2-hi table equals the GPU on every entry of its domain (8388608)",
        "the embedded lg2-lo table equals the GPU on every entry of its domain (8388608)",
        "the embedded ex2-pos table equals the GPU on every entry of its domain (8388608)",
        "the embedded ex2-neg table equals the GPU on every entry of its domain (8388608)",
    } <= passed
    assert any(p.startswith("hw::Log2, hw::Exp2 and hw::Pow equal the GPU") for p in passed)
