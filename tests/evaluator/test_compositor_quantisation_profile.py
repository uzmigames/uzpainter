"""Quantisation profiles: a new project gets the current one, and an old one keeps its own."""

from __future__ import annotations

import re
from pathlib import Path

from tests.evaluator.native_case import run_case

# ── Native case ──────────────────────────────────────────────────────────────


def test_profile_registry_dispatch_and_pinning(evaluator_tests: Path) -> None:
    """2.3 (phase1.9), 2.2 and 3.3 (phase1.10): the registry holds the provisional, the
    isolated-linear, the half-alpha and the coverage-weights profile; a project evaluates with
    the profile it records (the sRGB8 coverage tie and the 32-bit float uniform colours tell
    isolated-linear and half-alpha apart, the three 1/3 fills in 32-bit float and an sRGB8
    coverage tie below 1/2 tell half-alpha and coverage-weights apart); after a synthetic profile
    B is registered, the projects stamped layerq-linear, isolated-linear and half-alpha still
    evaluate bit for bit as before and tiles of different profiles never serve each other; an
    unregistered profile fails explicitly."""
    passed, _ = run_case(evaluator_tests, "profile")
    assert {
        "the build registers painter-12.1-layerq-linear (over the base), "
        "painter-12.1-isolated-linear (isolated root), painter-12.1-isolated-half-alpha "
        "(isolated root, binary16 sRGB8 coverage, plain 32-bit float uniform colours) and "
        "painter-12.1-isolated-coverage-weights (coverage weights, fused read-out, grey of the "
        "unrounded components, binary16 sRGB8 coverage from 1/2 up), the current profile",
        "the built-in profiles are listed first, in registration order",
        "an unregistered profile id fails with unknown_profile",
        "a registration with a malformed or taken id fails with invalid_profile (an id never "
        "changes meaning)",
        "painter-12.1-layerq-linear and painter-12.1-isolated-linear give different RGB8 codes "
        "for the three 1/3 fills (the dispatch is observable)",
        "painter-12.1-isolated-linear and painter-12.1-isolated-half-alpha differ on the sRGB8 "
        "coverage tie and on the 32-bit float uniform colours",
        "painter-12.1-isolated-half-alpha and painter-12.1-isolated-coverage-weights differ on "
        "the three 1/3 fills in 32-bit float and on the sRGB8 coverage tie below 1/2",
        "a synthetic profile painter-12.1-synthetic-b registers",
        "after profile B is registered, the projects stamped painter-12.1-layerq-linear, "
        "painter-12.1-isolated-linear and painter-12.1-isolated-half-alpha evaluate with their "
        "own profiles: their results are unchanged bit for bit (same evaluator and a fresh one)",
        "those projects are still served by their own cached tiles",
        "a project stamped B evaluates with B's rules (here those of painter-12.1-isolated-linear)",
        "tiles of different profiles never serve each other (subtree hashes are seeded by the "
        "profile)",
        "a project stamped with an unregistered profile fails with unknown_profile",
    } <= passed
    for fmt in ("RGB8", "sRGB8", "RGB32F"):
        assert (
            f"{fmt}: a project stamped painter-12.1-isolated-linear evaluates its root isolated, "
            "composited over the base at read-out"
        ) in passed
        assert (
            f"{fmt}: a project stamped painter-12.1-isolated-half-alpha evaluates its root "
            "isolated, the sRGB8 coverage written through binary16 and 32-bit float uniform "
            "colours plain"
        ) in passed
        assert (
            f"{fmt}: a project stamped painter-12.1-isolated-coverage-weights evaluates its "
            "layers with the coverage weights, its read-out fused and the sRGB8 coverage through "
            "binary16 from 1/2 up"
        ) in passed


def test_new_projects_are_stamped_with_the_current_profile() -> None:
    """The store stamps new (census) projects with the id of `evaluator::kCurrentProfile`; it
    spells the id out because the store does not depend on the evaluator."""
    src = Path(__file__).resolve().parents[2] / "src"
    header = (src / "evaluator" / "profile.h").read_text(encoding="utf-8")
    current = re.search(r"kCurrentProfile = (\w+);", header)
    assert current is not None
    value = re.search(rf'{current.group(1)} = "([^"]+)";', header)
    assert value is not None and value.group(1) == "painter-12.1-isolated-coverage-weights"
    census = (src / "store" / "census.cpp").read_text(encoding="utf-8")
    assert re.findall(r'evaluator_profile = "([^"]+)";', census) == [value.group(1)]
