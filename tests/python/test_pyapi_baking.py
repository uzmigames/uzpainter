"""`uzpainter.baking.BakingParameters` and `properties.Property` over the native bake
parameter model (phase3.1_baker-request-model items 3.1 and 5.2; decision 323).

The facade's keys, values and metadata equal the authored table `assets/defaults/baking.json`
(UzmiGames data), `set()` is one transaction kept through save and reopen, and every refusal
decision 323 lists raises before any change.
"""

from __future__ import annotations

from typing import Any

from tests.python.conftest import Run
from tools.bake import bake_defaults as bd


def ok(report: dict[str, Any]) -> Any:
    assert report["status"] == "ok", report.get("error", {}).get("traceback", report)
    return report["result"]


def strict(a: Any, b: Any) -> bool:
    """JSON equality that keeps every type apart (`True != 1`, `1 != 1.0`)."""
    if type(a) is not type(b):
        return False
    if isinstance(a, dict):
        return a.keys() == b.keys() and all(strict(a[k], b[k]) for k in a)
    if isinstance(a, list):
        return len(a) == len(b) and all(strict(x, y) for x, y in zip(a, b, strict=True))
    return bool(a == b)


def as_json(value: Any) -> Any:
    """A table value as the capture writes `value()`: pairs as lists."""
    return list(value) if isinstance(value, tuple) else value


# ── Every lane: the facade against the authored table ──────────────────────────────────────────

READBACK = """
from uzpainter import baking, properties
import uzpainter.project as sproject
create()
t = ts.all_texture_sets()[0]
b = baking.BakingParameters.from_texture_set(t)
usages = ["Normal", "WorldSpaceNormal", "ID", "AO", "Curvature", "Position", "Thickness",
          "Height", "BentNormals", "Opacity"]

def describe(group):
    out = []
    for key, p in group.items():
        try:
            value = p.value()
        except uzpainter_native.NotYetSupported:
            value = None
        out.append({"short_name": p.short_name(), "key": key, "name": p.name(), "label": p.label(),
                    "widget_type": p.widget_type(), "enum_values": p.enum_values(), "value": value,
                    "pair": type(value).__name__ if isinstance(value, (tuple, list)) else None,
                    "is_property": isinstance(p, properties.Property)})
    return out

before = uzpainter_native.project.revision()
result = {
    "common": describe(b.common()),
    "bakers": {u: describe(b.baker(getattr(ts.MeshMapUsage, u))) for u in usages},
    "state": [b.get_curvature_method().name, sorted(u.name for u in b.get_enabled_bakers()),
              b.is_textureset_enabled()],
    "same": [b == baking.BakingParameters.from_texture_set_name(t.name()),
             b == baking.BakingParameters(uzpainter_native.textureset.all_texture_sets()[0].uid()),
             b.texture_set() == t],
    "revision": [before, uzpainter_native.project.revision()],
}
common, ao = b.common(), b.baker(ts.MeshMapUsage.AO)
cage = common["CageMode"]
baking.BakingParameters.set({common["DilationWidth"]: 4, cage: cage.enum_value("Custom file"),
                             common["MaxHeight"]: 0, ao["NbSecondary"]: 32})
result["set"] = [common["DilationWidth"].value(), cage.value(), common["MaxHeight"].value(),
                 ao["NbSecondary"].value(), uzpainter_native.project.revision() - before,
                 sproject.needs_saving()]
path = WORK + "/baking.spp"
sproject.save_as(path)
sproject.close()
sproject.open(path)
again = baking.BakingParameters.from_texture_set_name(t.name())
result["reopened"] = [again.common()["DilationWidth"].value(), again.common()["CageMode"].value(),
                      again.common()["MaxHeight"].value(),
                      again.baker(ts.MeshMapUsage.AO)["NbSecondary"].value()]
"""


def test_baking_parameters_equal_the_table_and_set_values_survive_reopen(facade: Run) -> None:
    result = ok(facade(READBACK))
    table = bd.load_table()
    for output_id, entries in bd.groups(table):
        name = output_id.rsplit("/", 1)[1]
        got = result["common"] if output_id == "baking/common" else result["bakers"][name]
        assert [g["key"] for g in got] == [e["short_name"] for e in entries], output_id
        for entry, g in zip(entries, got, strict=True):
            where = f"{output_id} {entry['short_name']}"
            assert g["short_name"] == g["key"] and g["is_property"], where
            for field in ("name", "label", "widget_type"):
                assert g[field] == entry[field], (where, field)
            assert g["enum_values"] == entry.get("enum_values", {}), where
            default = entry.get("initial_value", entry["default"])
            if "initial_by_resolution" in entry:
                default = entry["initial_by_resolution"]["256"]
            assert strict(as_json(g["value"]), as_json(default)), where
            if entry["type"] in ("IntPair", "FloatPair") and default is not None:
                assert g["pair"] == "tuple", (
                    where
                )  # the reference program documents value() -> Tuple
    state = table["texture_set_state"]
    assert result["state"] == [
        state["curvature_method"]["default"],
        state["enabled_bakers"]["default"],
        state["textureset_enabled"]["default"],
    ]
    assert result["same"] == [True, True, True]
    assert result["revision"][0] == result["revision"][1]  # reading changes nothing
    # One set() is one revision; the integer of an enum label is stored by its label.
    assert result["set"] == [4, 2, 0.0, 32, 1, True]
    assert result["reopened"] == [4, 2, 0.0, 32]


REFUSALS = """
from uzpainter import baking
create()
t = ts.all_texture_sets()[0]
b = baking.BakingParameters.from_texture_set(t)
common, ao = b.common(), b.baker(ts.MeshMapUsage.AO)
curvature = b.baker(ts.MeshMapUsage.Curvature)
dilation, cage = common["DilationWidth"], common["CageMode"]
before = [uzpainter_native.project.revision(), sp.project.needs_saving()]
set_ = baking.BakingParameters.set
result = {
    "wrong_type": raises(set_, {dilation: 1.5}),
    "bool_for_int": raises(set_, {dilation: True}),
    "enum_label": raises(set_, {cage: "Custom file"}),
    "unknown_enum": raises(set_, {cage: 7}),
    "pair_size": raises(set_, {common["OutputSize"]: (10, 10, 10)}),
    "not_a_property": raises(set_, {"DilationWidth": 4}),
    "out_of_range": raises(set_, {dilation: 100000}),
    # One refused value refuses the whole batch: the valid value is not stored either.
    "batch": raises(set_, {ao["NbSecondary"]: 32, dilation: -1}),
    "other_baker": raises(set_, {next(iter(curvature.values())): 0}),
    "output_initial": common["OutputSize"].value(),
    "curvature_initial": curvature["TonemappingBounds"].value(),
    "properties": raises(cage.properties),
    "unknown_label": raises(cage.enum_value, "No such label"),
    "state": [raises(b.set_curvature_method, baking.CurvatureMethod.FromNormalMap),
              raises(b.get_enabled_uv_tiles),
              raises(b.set_enabled_uv_tiles, []),
              raises(b.is_uv_tile_enabled, None),
              raises(b.set_uv_tile_enabled, None, True)],
    "after": [ao["NbSecondary"].value(), dilation.value(),
        uzpainter_native.project.revision() - before[0],
              sp.project.needs_saving() == before[1]],
}
"""


def test_baking_refusals_raise_before_any_change(facade: Run) -> None:
    result = ok(facade(REFUSALS))
    assert result["wrong_type"] == "ValueError: DilationWidth takes a Int value"
    assert result["bool_for_int"] == "ValueError: DilationWidth takes a Int value"
    assert result["enum_label"] == "ValueError: CageMode takes a Enum value"
    assert result["unknown_enum"] == "ValueError: CageMode has no enum value 7"
    assert result["pair_size"] == "ValueError: OutputSize takes a pair of two values"
    assert result["not_a_property"] == "TypeError: set() takes a dict keyed by Property"
    assert result["out_of_range"].startswith("NotYetSupported: DilationWidth = 100000 lies outside")
    assert result["batch"].startswith("NotYetSupported: DilationWidth = -1 lies outside")
    assert result["other_baker"] == (
        "NotYetSupported: storing the bake parameters of Curvature "
        "(owned by phase3.4_baker-curvature)"
    )
    assert result["output_initial"] == [8, 8]
    assert result["curvature_initial"] == [-1.0, 1.0]
    assert result["properties"].startswith("NotYetSupported: the meta properties of CageMode")
    assert result["unknown_label"] == "ValueError: CageMode has no enum value 'No such label'"
    for refused in result["state"]:
        assert refused.startswith("NotYetSupported: uzpainter_native.baking.BakingParameters."), (
            refused
        )
        assert refused.endswith("is a release gap (phase3.5_embree-bakers; decision 323)")
    assert result["after"] == [64, 32, 0, True]


BAKING_STATE = """
from uzpainter import baking
create()
t = ts.all_texture_sets()[0]
b = baking.BakingParameters.from_texture_set(t)
U = ts.MeshMapUsage
def state():
    p = baking.BakingParameters.from_texture_set(ts.all_texture_sets()[0])
    return [[u.name for u in p.get_enabled_bakers()], p.is_textureset_enabled(),
            p.is_baker_enabled(U.ID), p.is_baker_enabled(U.AO)]
revision = uzpainter_native.project.revision()
b.set_enabled_bakers([U.ID])
only_id = state()
b.set_baker_enabled(U.AO, True)
b.set_baker_enabled(U.ID, False)
b.set_textureset_enabled(False)
changed = state()
steps = uzpainter_native.project.revision() - revision
project.save_as(WORK + "/state.spp")
project.close()
project.open(WORK + "/state.spp")
result = {"only_id": only_id, "changed": changed, "steps": steps, "reopened": state()}
"""


def test_the_baking_state_of_a_texture_set_is_stored(facade: Run) -> None:
    """Which bakers run and whether the set is baked: one revision per call, kept by the file."""
    result = ok(facade(BAKING_STATE))
    assert result["only_id"] == [["ID"], True, True, False]
    assert result["changed"] == [["AO"], False, False, True]
    assert result["steps"] == 4
    assert result["reopened"] == result["changed"]


def test_initial_size_is_persisted_and_unobserved_creation_sizes_have_no_fallback(
    facade: Run,
) -> None:
    result = ok(
        facade(r"""
from uzpainter import baking
create(256)
def output_size():
    return baking.BakingParameters.from_texture_set(ts.all_texture_sets()[0]).common()["OutputSize"]
initial = output_size().value()
baking.BakingParameters.set({output_size(): (9, 10)})
ts.set_resolutions(ts.all_texture_sets(), ts.Resolution(1024, 256))
project.save_as(WORK + "/size.spp")
project.close()
project.open(WORK + "/size.spp")
explicit = output_size().value()
project.close()
create(4096)
unknown = raises(output_size().value)
baking.BakingParameters.set({output_size(): (8, 8)})
result = {"initial": initial, "explicit": explicit, "unknown": unknown,
          "set_unobserved": output_size().value()}
""")
    )
    assert result["initial"] == [8, 8]
    assert result["explicit"] == [9, 10]
    assert result["unknown"].startswith(
        "NotYetSupported: the default of OutputSize is not established"
    )
    assert result["set_unobserved"] == [8, 8]


# ── The bake job through the facade (phase3.3_baker-evidence-publication items 2.6, 3.4) ──────

BAKE_EVENTS = """
import threading
from uzpainter import baking, event
from uzpainter_facade import baking as fb
create()
t = ts.all_texture_sets()[0]
b = baking.BakingParameters.from_texture_set(t)
common, ao = b.common(), b.baker(ts.MeshMapUsage.AO)
log, stops = [], []

def on(e):
    log.append({"event": type(e).__name__, "thread": threading.get_ident(),
                "busy": sp.project.is_busy(), "progress": getattr(e, "progress", None),
                "status": getattr(getattr(e, "status", None), "name", None),
                "busy_arg": getattr(e, "busy", None)})
    if isinstance(e, event.BakingProcessAboutToStart):
        stops.append(e.stop_source)

for cls in (event.BakingProcessAboutToStart, event.BakingProcessProgress,
            event.BakingProcessEnded, event.BusyStatusChanged):
    event.DISPATCHER.connect_strong(cls, on)
# The reference program's default configuration enables bakers no binding holds yet: refused before
# any event.
result = {"default": raises(baking.bake_async, t), "default_events": len(log),
          "type": raises(baking.bake_async, "not a texture set")}
baking.BakingParameters.set({common["OutputSize"]: (8, 8), common["LowAsHigh"]: True,
                             common["RelativeScale"]: False, ao["Attenuation"]: 0,
                             ao["MaxDistanceRelativeScale"]: False})
revision = uzpainter_native.project.revision()

stop = fb.start(t, [ts.MeshMapUsage.AO])
result["busy_after_call"] = sp.project.is_busy()
uzpainter_native.event.drain()
result["run"] = log[:]
result["same_stop"] = len(stops) == 1 and stops[0] == stop
result["late_stop"] = stop.request_stop()
result["busy_after"] = sp.project.is_busy()
result["dispatcher"] = uzpainter_native.event.dispatcher_thread_id()

# A stop request cancels a running bake at once; another bake meanwhile is refused (busy).
del log[:]
baking.BakingParameters.set({common["OutputSize"]: (12, 12)})
big = fb.start(t, [ts.MeshMapUsage.AO])
result["busy_refusal"] = raises(fb.start, t, [ts.MeshMapUsage.AO])
result["stop"] = big.request_stop()
uzpainter_native.event.drain()
result["cancelled"] = log[:]
result["late_cancel"] = big.request_stop()

# The native job: kind bake, stopped before its commit point by the parity refusal.
baking.BakingParameters.set({common["OutputSize"]: (8, 8)})
before = uzpainter_native.project.revision()
job = uzpainter_native.baking.bake_async(t.name(), [ts.MeshMapUsage.AO])
result["native"] = [job.kind, raises(job.wait), job.receipt()["stopped"],
                    job.receipt()["committed"]]
result["revision"] = [revision, before, uzpainter_native.project.revision()]
"""


def test_bake_async_events_busy_and_cancel(facade: Run) -> None:
    """2.6, 3.4 (decision 355): a refused configuration raises before any event; a bake delivers
    BakingProcessAboutToStart (its StopSource), BusyStatusChanged(1), progress events in [0, 1],
    BakingProcessEnded and BusyStatusChanged(0), all on the dispatcher thread, is_busy() true only
    in between. Every usage is pending-evidence, so the bake ends Fail with nothing bound (decision
    001). A stop request cancels a running bake (Ended(Cancel)) and fails once it ended."""
    result = ok(facade(BAKE_EVENTS))
    assert result["default"].startswith("NotYetSupported: publishing Curvature"), result["default"]
    assert result["default_events"] == 0
    assert result["type"] == "TypeError: bake_async takes a TextureSet"
    run = result["run"]
    names = [entry["event"] for entry in run]
    assert names[0] == "BakingProcessAboutToStart" and names[1] == "BusyStatusChanged"
    assert names[-2:] == ["BakingProcessEnded", "BusyStatusChanged"]
    progress = [entry["progress"] for entry in run if entry["event"] == "BakingProcessProgress"]
    assert progress and progress == sorted(progress) and all(0.0 <= p <= 1.0 for p in progress)
    assert set(names[2:-2]) == {"BakingProcessProgress"}
    assert [run[1]["busy_arg"], run[-1]["busy_arg"]] == [True, False]
    assert run[0]["busy"] is False and all(entry["busy"] for entry in run[1:-1])
    assert run[-2]["status"] == "Fail"
    assert {entry["thread"] for entry in run} == {result["dispatcher"]}
    assert result["busy_after_call"] is True and result["busy_after"] is False
    assert result["same_stop"] is True and result["late_stop"] is False
    assert result["busy_refusal"].startswith("BusyError"), result["busy_refusal"]
    assert result["stop"] is True and result["late_cancel"] is False
    cancelled = [entry for entry in result["cancelled"] if entry["event"] == "BakingProcessEnded"]
    assert [entry["status"] for entry in cancelled] == ["Cancel"]
    kind, error, stopped, committed = result["native"]
    assert kind == "bake" and stopped == "before_commit" and committed is None
    assert error.startswith("NotYetSupported: publishing AO of texture set"), error
    assert "pending-evidence (decision 001)" in error
    revision, before, after = result["revision"]
    assert after == before == revision + 2  # the two set() calls; no bake committed
