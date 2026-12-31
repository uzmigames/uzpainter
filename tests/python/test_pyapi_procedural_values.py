"""Public source value types: the resolution types, without procedural evaluation."""

from __future__ import annotations

from tests.python.capability_trace import traced
from tests.python.conftest import Run


def test_invalid_resolution_assignment_preserves_value_and_project(facade: Run) -> None:
    report = facade("""
import dataclasses
create()
before = uzpainter_native.project.revision()
value = source.ResolutionOverride(source.ResolutionMode.Custom, (128, 4096), 0)
error = raises(setattr, value, 'value', (257, 512))
result = {
    'error': error,
    'value': list(value.value),
    'dataclass': dataclasses.is_dataclass(value),
    'aliases': source.ResolutionMode.Document is source.ResolutionMode.Asset
        and source.ResolutionMode.Manual is source.ResolutionMode.Custom,
    'revision_unchanged': uzpainter_native.project.revision() == before,
}
""")
    assert report["status"] == "ok", report
    assert report["result"] == {
        "error": "ValueError: Attribut 'value': resolution values should be a power of 2",
        "value": [128, 4096],
        "dataclass": True,
        "aliases": True,
        "revision_unchanged": True,
    }


def test_resolution_dataclass_contract_and_individual_field_trace(facade: Run) -> None:
    report = facade(
        traced("""
import dataclasses
import inspect
value = source.ResolutionOverride(source.ResolutionMode.Auto, (128, 256), 0)
fields = dataclasses.fields(value)
assert [field.name for field in fields] == ['mode', 'value', 'log2_offset']
assert all(field.default is dataclasses.MISSING and field.default_factory is dataclasses.MISSING
           for field in fields)
assert all(parameter.default is inspect.Parameter.empty
           for parameter in inspect.signature(source.ResolutionOverride).parameters.values())
assert vars(value) == {'mode': source.ResolutionMode.Auto, 'value': (128, 256), 'log2_offset': 0}
assert dataclasses.asdict(value) == vars(value)
assert repr(value) == ('ResolutionOverride(mode=' + repr(source.ResolutionMode.Auto)
                       + ', value=(128, 256), log2_offset=0)')
for name, replacement in [('mode', 'unvalidated'), ('value', [256, 512]), ('log2_offset', 1.5)]:
    _TRACE['mark']('write/' + name)
    setattr(value, name, replacement)
    _TRACE['mark']('read/' + name)
    assert getattr(value, name) == replacement
_TRACE['mark']('contract')
before = vars(value).copy()
error = raises(setattr, value, 'value', [257, 512])
assert vars(value) == before
assert error.startswith('ValueError:')
for name in ('mode', 'value', 'log2_offset'):
    delattr(value, name)
assert vars(value) == {}
result = True
""")
    )
    assert report["status"] == "ok", report
    result, trace = report["result"]
    assert result is True
    prefix = "uzpainter.source.ResolutionOverride."
    for name in ("mode", "value", "log2_offset"):
        for action in ("read", "write"):
            assert {
                symbol for symbol in trace[action + "/" + name] if symbol.startswith(prefix)
            } == {prefix + name}
