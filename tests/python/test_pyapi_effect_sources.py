"""Stored generator and filter effects expose their procedural through `get_source()` (phase3.1
item 2.6). The pins are synthetic test references."""

from __future__ import annotations

import subprocess
from pathlib import Path

import pytest

from tests.export.conftest import export_tests as export_tests
from tests.python.conftest import Run
from tests.python.test_pyapi_native import ok


@pytest.fixture
def effects_project(run: Run, export_tests: Path, tmp_path: Path) -> None:  # noqa: F811
    ok(
        run("""
create(128)
project.save_as(WORK + "/effects.uzp")
project.close()
result = True
""")
    )
    process = subprocess.run(
        [str(export_tests), "procedural-effects", str(tmp_path / "effects.uzp")],
        capture_output=True,
        text=True,
        timeout=120,
        check=False,
    )
    assert process.returncode == 0, process.stdout + process.stderr


@pytest.mark.parametrize("api", ["run", "facade"])
def test_effect_sources_read_and_refuse_edits_before_mutation(
    api: str, request: pytest.FixtureRequest, effects_project: None
) -> None:
    execute: Run = request.getfixturevalue(api)
    script = """
if FACADE:
    modes, override = source.ResolutionMode, source.ResolutionOverride
    custom = modes.Custom
else:
    modes, override = source._ResolutionMode, source._ResolutionOverride
    custom = modes.Manual

def sources():
    host = ls.get_root_layer_nodes(ts.get_active_stack())[0]
    generator, filter_, empty = host.content_effects()
    assert isinstance(generator, ls.GeneratorEffectNode)
    assert isinstance(filter_, ls.FilterEffectNode)
    assert isinstance(empty, ls.GeneratorEffectNode)
    assert empty.get_source() is None
    return generator.get_source(), filter_.get_source()

def identity(value):
    return (value.resource_id if FACADE else value.resource_id()).url()

def unchanged(call, *args):
    revision = uzpainter_native.project.revision()
    error = raises(call, *args)
    assert error is not None, args
    assert uzpainter_native.project.revision() == revision, error
    return error

uzpainter_native.project.open(WORK + "/effects.uzp")
generator, filter_ = sources()
assert isinstance(generator, source.SourceSubstance)
assert isinstance(filter_, source.SourceSubstance)
assert identity(generator) == "resource://uzasset/test-generator/ridge?version=2"
assert identity(filter_) == "resource://uzasset/test-filter/blur?version=1"
parameters = {"amount": 0.25, "$randomseed": 3, "label": "a"}
assert generator.get_parameters() == parameters
copied = generator.get_parameters()
copied["amount"] = 0.5
assert generator.get_parameters() == parameters
assert filter_.get_parameters() == {"radius": 2.0}
read = generator.resolution
assert read.mode == custom and tuple(read.value) == (256, 256) and read.log2_offset == 0
# Recorded in the reference program (tier0/api-probes/source-substance-booleans-filter, r1 and r2).
unavailable = "ValueError: Resolution property is not available on a FilterEffectNode."
assert raises(getattr, filter_, "resolution") == unavailable
single = "EditionContextException: Only valid in single channel context"
assert raises(getattr, filter_, "active_output") == single
assert "active_output requires" in raises(getattr, generator, "active_output")
assert raises(getattr, generator, "image_outputs").startswith("UnsupportedProcedural:")

errors = {}
errors["generator parameters"] = unchanged(generator.set_parameters, {"amount": 0.5})
larger = override(custom, (512, 512), 0)
errors["generator resolution"] = unchanged(setattr, generator, "resolution", larger)
errors["filter parameters"] = unchanged(filter_.set_parameters, {"radius": 3.0})
automatic = override(modes.Auto, (128, 128), 0)
errors["filter resolution"] = unchanged(setattr, filter_, "resolution", automatic)
errors["active output"] = unchanged(setattr, generator, "active_output", "mask")
assert generator.get_parameters() == parameters
assert filter_.get_parameters() == {"radius": 2.0}
assert tuple(generator.resolution.value) == (256, 256)

uzpainter_native.project.close()
uzpainter_native.project.open(WORK + "/effects.uzp")
generator, filter_ = sources()
assert generator.get_parameters() == parameters
assert filter_.get_parameters() == {"radius": 2.0}
uzpainter_native.project.close()
result = errors
"""
    errors = ok(execute(f"FACADE = {api == 'facade'!r}\n" + script))
    # The reference program's ValueError precedes every other check of a filter's resolution.
    assert errors["filter resolution"] == (
        "ValueError: Resolution property is not available on a FilterEffectNode."
    ), errors
    # No backend evaluates generator or filter effects yet: edits are refused, naming the owner.
    assert errors["generator parameters"].startswith("NotYetSupported:"), errors
    assert "phase3.2_proc-generator-families" in errors["generator parameters"], errors
    assert "phase3.2_proc-generator-families" in errors["generator resolution"], errors
    assert "phase3.2_proc-filter-families" in errors["filter parameters"], errors
    assert "active_output requires" in errors["active output"], errors


@pytest.fixture
def observations_project(run: Run, export_tests: Path, tmp_path: Path) -> None:  # noqa: F811
    """The effects layout with every procedural reference pinned in the reserved observation family
    (decision 362) and no observation namespace: nothing binds them."""
    ok(
        run("""
create(128)
project.save_as(WORK + "/observations.uzp")
project.close()
result = True
""")
    )
    process = subprocess.run(
        [str(export_tests), "procedural-observations", str(tmp_path / "observations.uzp")],
        capture_output=True,
        text=True,
        timeout=120,
        check=False,
    )
    assert process.returncode == 0, process.stdout + process.stderr


@pytest.mark.parametrize("api", ["run", "facade"])
def test_reserved_observation_sources_have_no_legacy_reading(
    api: str, request: pytest.FixtureRequest, observations_project: None
) -> None:
    """Phase3.1 item 2.6g: a host fill source, a generator and a Filter pinned in the reserved
    observation family, without a binding, refuse the three getters and a valid no-op
    `set_parameters` with UnsupportedProcedural, leaving the revision unchanged: no pin,
    parameters or outputs are fabricated (the observed getters are item 2.6h)."""
    execute: Run = request.getfixturevalue(api)
    script = """
uzpainter_native.project.open(WORK + "/observations.uzp")
host = ls.get_root_layer_nodes(ts.get_active_stack())[0]
generator, filter_, empty = host.content_effects()

def refusals(handle, parameters):
    revision = uzpainter_native.project.revision()
    errors = [
        raises(handle.get_parameters),
        raises(lambda: handle.resource_id if FACADE else handle.resource_id()),
        raises(lambda: handle.image_outputs),
        raises(handle.set_parameters, parameters),
    ]
    return {"errors": errors, "unchanged": uzpainter_native.project.revision() == revision}

result = {
    "filter": refusals(filter_.get_source(), {"radius": 2.0}),
    "generator": refusals(generator.get_source(), {"amount": 0.25}),
    "host": refusals(host.get_source(ts.ChannelType.BaseColor), {"amount": 0.5}),
}
uzpainter_native.project.close()
"""
    outcome = ok(execute(f"FACADE = {api == 'facade'!r}\n" + script))
    for source, observed in outcome.items():
        assert observed["unchanged"] is True, source
        for error in observed["errors"]:
            assert error is not None and error.startswith("UnsupportedProcedural:"), (source, error)
            # The unbound Filter refuses through its observed getters, the others as reserved.
            assert "decision 362" in error, (source, error)


@pytest.mark.parametrize("api", ["run", "facade"])
def test_effect_source_transactions_roll_back_and_handles_go_stale(
    api: str, request: pytest.FixtureRequest, effects_project: None
) -> None:
    execute: Run = request.getfixturevalue(api)
    script = """
uzpainter_native.project.open(WORK + "/effects.uzp")
host = ls.get_root_layer_nodes(ts.get_active_stack())[0]
generator_node, filter_node, _ = host.content_effects()
generator, filter_ = generator_node.get_source(), filter_node.get_source()
parameters = {"amount": 0.25, "$randomseed": 3, "label": "a"}

def edit_in_transaction():
    with uzpainter_native.Transaction("supported rename with an unsupported effect edit"):
        host.set_name("renamed host")
        generator.set_parameters({"amount": 0.5})

revision = uzpainter_native.project.revision()
errors = {"transaction": raises(edit_in_transaction)}
assert errors["transaction"] is not None
assert uzpainter_native.project.revision() == revision
assert host.get_name() == "procedural host"
assert generator.get_parameters() == parameters

ls.delete_node(generator_node)
assert uzpainter_native.project.revision() == revision + 1
errors["stale read"] = raises(generator.get_parameters)
errors["stale edit"] = raises(generator.set_parameters, {"amount": 0.5})
errors["stale resolution"] = raises(getattr, generator, "resolution")
assert uzpainter_native.project.revision() == revision + 1
assert filter_.get_parameters() == {"radius": 2.0}
uzpainter_native.project.close()
result = errors
"""
    errors = ok(execute(script))
    # The whole transaction rolls back, including its supported rename.
    assert "phase3.2_proc-generator-families" in errors["transaction"], errors
    for name in ("stale read", "stale edit", "stale resolution"):
        assert errors[name] is not None and errors[name].startswith("ValueError:"), errors
