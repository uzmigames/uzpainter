"""Features the compositor does not have are refused before any change to the document."""

from __future__ import annotations

from pathlib import Path

from tests.evaluator.native_case import run_case


def test_excluded_features_raise_not_yet_supported_before_any_mutation(
    evaluator_tests: Path,
) -> None:
    """3.3 (decision 082): every excluded feature of the Phase 1 subset, requested through a
    transaction, fails with NotYetSupported naming its owner task and leaves the document, its
    revision, records and save state unchanged; the features the evaluator refuses itself fail
    evaluation with a kind whose API class is NotYetSupported before any tile is allocated; a
    supported request commits; a project that already holds a gap stays editable elsewhere."""
    passed, _ = run_case(evaluator_tests, "not-yet-supported")
    assert any(p.startswith("every excluded feature (32:") for p in passed)
    assert any(p.startswith("the 26 features the evaluator refuses itself") for p in passed)
    assert {
        "unsupported_node, unsupported_blend_mode and unsupported_source are NotYetSupported; "
        "invalid_argument and not_found ValueError; missing_resource ResourceNotFoundError; "
        "internal RuntimeError",
        "a supported request (opacity, UV projection with Nearest, a content levels effect) "
        "commits and evaluates",
        "an edit of a supported node commits in a project that holds an instance layer; touching "
        "the instance fails with NotYetSupported",
    } <= passed
