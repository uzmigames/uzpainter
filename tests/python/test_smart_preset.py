"""Portable smart presets (`src/python/smart_preset.h`, decision 438; tasks
phase3.5_smart-material-recipes items 2.1, 2.3, 2.5, 3.2, 3.3 and 3.5, phase3.4_smart-mask-recipes
items 2.1 and 3.2, and phase6_portable-materials item 1.3): a group or a mask written as a folder
from one project and inserted in another, the slots a target fills, and `apply_smart`, the native
`painter_layer_stack.py smart`.

CPU only. Every expected value is UzPainter's own: nothing here states a reference output."""

from __future__ import annotations

import hashlib
import json
from pathlib import Path
from typing import Any

import cv2
import numpy as np
import pytest

from tests.python.conftest import Run
from tests.python.test_production_profile import SETUP, ok, shape_maps

# Appended to `SETUP`: the material the tests carry, and what they compare it by.
PRESET = """
import hashlib
nls = uzpainter_native.layerstack
snapshot = uzpainter_native.diagnostics.snapshot_layer_tree
KEYS = ("node", "kind", "name", "visible", "slot", "index", "params")

def mesh_maps():
    bind("AO", "ao.png")
    bind("Curvature", "curvature.png")

def image(name, group=None):
    usage = resource.Usage.TEXTURE
    return resource.import_project_resource(WORK + "/" + name, usage, group=group).identifier()

def fill_of(at, name, **channels):
    fill = ls.insert_fill(at)
    fill.set_name(name)
    fill.active_channels = {CT.__members__[c] for c in channels}
    for channel, value in channels.items():
        fill.set_source(CT.__members__[channel], value)
    return fill

def triplanar(fill, scale):
    fill.set_projection_mode(ls.ProjectionMode.Triplanar)
    p = fill.get_projection_parameters()
    p.uv_transformation.scale = [scale, scale]
    fill.set_projection_parameters(p)

def masked(fill):
    fill.add_mask(ls.MaskBackground.Black)
    return ls.InsertPosition.inside_node(fill, ls.NodeStack.Mask)

def material(stack):
    # An image, uniform colours, an own grunge cut by levels, an own smart mask, in a group.
    group = ls.insert_group(top(stack))
    group.set_name("Rusted Plate, worn")
    inside = lambda: ls.InsertPosition.inside_node(group, ls.NodeStack.Substack)
    base = fill_of(inside(), "Swatch", BaseColor=image("swatch.png", "swatches"))
    triplanar(base, 3.0)
    rust = fill_of(inside(), "Rust", BaseColor=cm.Color(0.31, 0.12, 0.05), Roughness=grey(0.8))
    rust.set_opacity(0.7, CT.BaseColor)
    at = masked(rust)
    grunge = ls.insert_fill(at)
    grunge.set_source(None, resource.search("veins")[0].identifier())
    triplanar(grunge, 2.0)
    levels = ls.insert_levels_effect(at)
    cut = levels.get_parameters()
    cut.input_min, cut.input_max, cut.clamp = 0.2, 0.7, True
    levels.set_parameters(cut)
    dirt = fill_of(inside(), "Grime", Roughness=grey(0.95), Height=grey(-0.02))
    ls.insert_smart_mask(masked(dirt), resource.search("Dirt Cavities")[0].identifier())
    return group

def native(node):
    return nls.get_node_by_uid(node.uid())

def tree(root):
    # The subtree of `root` without uids, so two projects compare.
    nodes = snapshot()["nodes"]
    keep, out = {root}, []
    for node in nodes:
        if node["uid"] in keep or node["parent"] in keep:
            keep.add(node["uid"])
            record = {k: node[k] for k in KEYS}
            params = record["params"] = dict(node["params"])
            for key in ("content_effects", "children"):
                params[key] = len(params.get(key) or [])
            if params.get("mask"):
                params["mask"] = {**params["mask"], "effects": len(params["mask"]["effects"])}
            if node["uid"] == root:
                record["index"] = params["preset_ref"] = None
            out.append(record)
    return out

def maps(folder):
    out = {}
    for name in ("basecolor", "roughness", "height"):
        write(folder + "-" + name, name=name, letters="RGB" if name == "basecolor" else "L")
        with open(f"{WORK}/{folder}-{name}/map.png", "rb") as file:
            out[name] = hashlib.sha256(file.read()).hexdigest()
    return out

def stored():
    return sorted(str(r.url()) for r in uzpainter_native.resource.list_project_resources())

def revision():
    return uzpainter_native.project.revision()
"""


def swatch(folder: Path) -> None:
    """A 64 x 64 image, four tones."""
    image = np.zeros((64, 64, 3), np.uint8)
    image[:32, :32], image[:32, 32:] = (40, 60, 120), (60, 90, 170)
    image[32:, :32], image[32:, 32:] = (30, 40, 80), (90, 120, 200)
    assert cv2.imwrite(str(folder / "swatch.png"), image)


@pytest.fixture
def images(tmp_path: Path) -> None:
    shape_maps(tmp_path)
    swatch(tmp_path)


def recipe(folder: Path) -> dict[str, Any]:
    document: dict[str, Any] = json.loads(
        (folder / "smart-preset.json").read_text(encoding="utf-8")
    )
    return document


@pytest.mark.usefixtures("images")
def test_a_material_goes_into_a_fresh_project_unchanged(facade: Run, tmp_path: Path) -> None:
    """3.2, 3.5: exported from one project and inserted in another of the same mesh and settings,
    the group has the same nodes and parameters, the same images by content and the same exported
    maps; exporting it again gives the same bytes. It is an editable group, and an edit keeps the
    provenance."""
    result = ok(
        facade(
            SETUP
            + PRESET
            + """
stack = production()
mesh_maps()
group = material(stack)
first = {"tree": tree(group.uid()), "maps": maps("a")}
before = revision()
written = nls.export_smart_preset(native(group), WORK + "/plate")
assert revision() == before
project.close()

stack = production()
mesh_maps()
fill_of(top(stack), "Below", BaseColor=grey(0.5))
at_open = revision()
inserted = ls.insert_smart_material(top(stack), WORK + "/plate")
one_revision = revision() - at_open
second = {"tree": tree(inserted.uid()), "maps": maps("b")}
again = nls.export_smart_preset(native(inserted), WORK + "/plate-again")
node = next(n for n in snapshot()["nodes"] if n["uid"] == inserted.uid())
roots = [n.get_name() for n in ls.get_root_layer_nodes(stack)]
[grime, rust, base] = inserted.sub_layers()
rust.set_source(CT.Roughness, grey(0.3))
edited = next(n for n in snapshot()["nodes"] if n["uid"] == inserted.uid())
result = {"first": first, "second": second, "written": written, "again": again, "roots": roots,
          "one_revision": one_revision, "type": str(inserted.get_type()),
          "preset_ref": node["params"]["preset_ref"],
          "kept": edited["params"]["preset_ref"], "stored": stored(),
          "levels": rust.mask_effects()[0].get_parameters().input_max,
          "swatch": base.get_source(CT.BaseColor).resource_id.url()}
"""
        )
    )
    assert result["first"] == result["second"]
    assert len(set(result["first"]["maps"].values())) == 3
    assert result["roots"] == ["Rusted Plate, worn", "Below", "Layer 1"]
    assert result["one_revision"] == 1
    digest = result["written"]["digest"]
    assert result["preset_ref"] == {
        "kind": "smart_material",
        "asset": "uzasset://smart-material/rusted_plate_worn@1",
        "digest": digest,
    }
    assert result["kept"] == result["preset_ref"]
    assert result["levels"] == pytest.approx(0.7)
    assert result["swatch"].endswith("/swatch")
    sha256 = hashlib.sha256((tmp_path / "swatch.png").read_bytes()).hexdigest()
    first, again = tmp_path / "plate", tmp_path / "plate-again"
    names = [
        sorted(p.relative_to(root).as_posix() for p in root.rglob("*") if p.is_file())
        for root in (first, again)
    ]
    assert names[0] == names[1] == [f"resources/{sha256}.png", "smart-preset.json"]
    for name in names[0]:
        assert (first / name).read_bytes() == (again / name).read_bytes()
    document = recipe(first)
    assert document["requires"] == {
        "assets": [
            "uzasset://production-grunge/cell-veins@1",
            "uzasset://production-mask/dirt-cavities@2",
        ],
        "channels": ["BaseColor", "Height", "SpecularRoughness"],
        "color_management": "legacy",
        "evaluator_profile": "uzp-production-1",
    }
    assert [r["group"] for r in document["resources"]] == ["swatches"]
    assert document["provenance"]["node"] == "Rusted Plate, worn"
    assert document["extent_cm"] > 0
    assert tmp_path.as_posix() not in json.dumps(document)
    assert result["again"]["digest"] == digest


@pytest.mark.usefixtures("images")
def test_an_exact_project_takes_what_it_can_evaluate_and_refuses_the_rest(facade: Run) -> None:
    """3.3: a material whose grunge the project's profile does not serve fails with
    `UnsupportedProcedural`; nothing is attached or imported and the revision stays. One of uniform
    colours and a UV image goes in."""
    result = ok(
        facade(
            SETUP
            + PRESET
            + """
stack = production()
mesh_maps()
nls.export_smart_preset(native(material(stack)), WORK + "/plate")
project.close()

stack = create()
kept = ls.insert_fill(top(stack))
before = (revision(), snapshot(), stored())
try:
    ls.insert_smart_material(top(stack), WORK + "/plate")
except uzpainter_native.UnsupportedProcedural as error:
    refused = {"asset": error.asset, "gap": isinstance(error, uzpainter_native.NotYetSupported)}
unchanged = before == (revision(), snapshot(), stored())

group = ls.insert_group(top(stack))
inside = ls.InsertPosition.inside_node(group, ls.NodeStack.Substack)
fill_of(inside, "Plain", BaseColor=cm.Color(0.2, 0.4, 0.6), Roughness=grey(0.4))
group.set_name("Plain")
first = {"tree": tree(group.uid()), "maps": maps("a")}
written = nls.export_smart_preset(native(group), WORK + "/plain")
project.close()
stack = create()
ls.insert_fill(top(stack))
inserted = ls.insert_smart_material(top(stack), WORK + "/plain")
second = {"tree": tree(inserted.uid()), "maps": maps("b")}
result = {"refused": refused, "unchanged": unchanged, "same": first == second, "written": written}
"""
        )
    )
    assert result["refused"]["gap"] and result["refused"]["asset"].startswith(
        "uzasset://production-"
    )
    assert result["unchanged"] and result["same"]
    assert result["written"]["assets"] == [] and "extent_cm" not in result["written"]


@pytest.mark.usefixtures("images")
def test_a_mask_goes_into_another_layer_s_mask(facade: Run) -> None:
    """2.1, 3.2 of the smart masks: the effects of a mask, in their order, above, below or on top of
    the ones already there; never outside a mask stack."""
    result = ok(
        facade(
            SETUP
            + PRESET
            + """
stack = production()
mesh_maps()
group = material(stack)
[grime, rust, base] = group.sub_layers()
written = nls.export_smart_preset(native(rust), WORK + "/veins", kind="smart_mask", name="Vein cut")
nls.export_smart_preset(native(group), WORK + "/plate")
target = fill_of(top(stack), "Target", BaseColor=grey(0.2))
at = masked(target)
inside = ls.insert_smart_mask(at, WORK + "/veins")
own = ls.insert_levels_effect(at)
own.set_name("Own")
names = lambda: [e.get_name() for e in target.mask_effects()]
stacks = [names()]
ls.insert_smart_mask(ls.InsertPosition.below_node(own), WORK + "/veins")
stacks.append(names())
ls.insert_smart_mask(ls.InsertPosition.above_node(own), WORK + "/veins")
stacks.append(names())
effects = [n for n in snapshot()["nodes"] if n["parent"] == target.uid()]
refs = {n["name"]: n["params"]["preset_ref"] for n in effects}
content = ls.InsertPosition.inside_node(target, ls.NodeStack.Content)
bare = fill_of(top(stack), "Bare", BaseColor=grey(0.2))
no_mask = ls.InsertPosition.inside_node(bare, ls.NodeStack.Mask)
before = (revision(), snapshot(), stored())
native_top = nls.InsertPosition.from_textureset_stack(
    uzpainter_native.textureset.get_active_stack())
native_mask = nls.InsertPosition.inside_node(native(target), nls.NodeStack.Mask)
refusals = [
    raises(ls.insert_smart_mask, content, WORK + "/veins"),
    raises(ls.insert_smart_mask, top(stack), WORK + "/veins"),
    raises(ls.insert_smart_mask, no_mask, WORK + "/veins"),
    raises(nls.insert_smart_preset, native_top, WORK + "/veins"),
    raises(nls.insert_smart_preset, native_mask, WORK + "/plate"),
    raises(ls.insert_smart_material, at, WORK + "/plate"),
]
result = {"written": written, "stacks": stacks, "refs": refs, "refusals": refusals,
          "inserted": [n.get_name() for n in inside],
          "unchanged": before == (revision(), snapshot(), stored())}
"""
        )
    )
    preset = ["Levels", "Fill"]
    assert result["inserted"] == ["Fill", "Levels"]
    assert result["stacks"] == [
        ["Own", *preset],
        ["Own", *preset, *preset],
        [*preset, "Own", *preset, *preset],
    ]
    assert result["refs"]["Own"] is None
    assert result["refs"]["Fill"]["asset"] == "uzasset://smart-mask/vein_cut@1"
    assert result["refs"]["Fill"]["digest"] == result["written"]["digest"]
    assert result["written"]["channels"] == []
    assert all(r is not None and r.startswith("ValueError") for r in result["refusals"]), result
    assert result["unchanged"]


@pytest.mark.usefixtures("images")
def test_the_slots_take_the_masks_of_the_target(facade: Run, tmp_path: Path) -> None:
    """phase6_portable-materials 1.3: `[slot root] ...` with an empty black mask is a slot. An image
    given for its key goes into every layer of that key; the others stay open and paint nothing."""
    mask = np.zeros((256, 256), np.uint8)
    mask[:, :64] = 255
    assert cv2.imwrite(str(tmp_path / "M_root.png"), mask)
    result = ok(
        facade(
            SETUP
            + PRESET
            + """
def slot(at, name, value):
    fill = fill_of(at, name, Roughness=grey(value))
    fill.add_mask(ls.MaskBackground.Black)

def under(node):
    nodes = snapshot()["nodes"]
    return {n["name"]: [e["name"] for e in nodes if e["parent"] == n["uid"]]
            for n in nodes if n["parent"] == node.uid()}

stack = production()
group = ls.insert_group(top(stack))
group.set_name("Horn")
inside = lambda: ls.InsertPosition.inside_node(group, ls.NodeStack.Substack)
fill_of(inside(), "Base", Roughness=grey(0.0))
slot(inside(), "[slot root] Gum", 1.0)
slot(inside(), "[slot root] Blood", 1.0)
slot(inside(), "[slot tip] Pale point", 1.0)
fill_of(inside(), "[slot none] no mask", Height=grey(0.0))
nls.export_smart_preset(native(group), WORK + "/horn")
project.close()

stack = production()
native_top = nls.InsertPosition.from_textureset_stack(
    uzpainter_native.textureset.get_active_stack())
insert = lambda **slots: nls.insert_smart_preset(native_top, WORK + "/horn", slots=slots)
wrong = raises(insert, gum=WORK + "/M_root.png")
missing = raises(insert, root=WORK + "/no.png")
before = revision()
horn = insert(root=WORK + "/M_root.png")
write("rough")
result = {"wrong": wrong, "missing": missing, "steps": revision() - before,
          "open": nls.open_slots(horn), "effects": under(horn), "stored": stored()}
"""
        )
    )
    assert result["wrong"] == "ValueError: 'Horn' has no slot 'gum': it has root, tip"
    assert "no.png" in result["missing"] and result["steps"] == 1
    assert result["open"] == {"tip": ["[slot tip] Pale point"]}
    filled = {name: effects for name, effects in result["effects"].items() if effects}
    assert filled == {"[slot root] Gum": ["M_root"], "[slot root] Blood": ["M_root"]}
    assert len([url for url in result["stored"] if "/M_root?" in url]) == 1
    rough = cv2.imread(str(tmp_path / "rough" / "map.png"), cv2.IMREAD_UNCHANGED)
    np.testing.assert_array_equal(rough, mask)


@pytest.mark.usefixtures("images")
def test_what_a_folder_cannot_carry_or_a_project_cannot_take_is_refused(
    facade: Run, tmp_path: Path
) -> None:
    """Nothing is written for a node a folder cannot hold, and nothing is inserted from a folder
    that is not whole or that the stack does not fit."""
    result = ok(
        facade(
            SETUP
            + PRESET
            + """
import json, os, shutil
stack = production()
mesh_maps()
group = material(stack)
plate = native(group)
export_preset = nls.export_smart_preset
export_preset(plate, WORK + "/plate")
[grime, rust, base] = group.sub_layers()
writes = {
    "exists": raises(export_preset, plate, WORK + "/plate"),
    "fill": raises(export_preset, native(rust), WORK + "/none"),
    "no mask": raises(export_preset, native(base), WORK + "/none", kind="smart_mask"),
    "kind": raises(export_preset, plate, WORK + "/none", kind="smart"),
    "name": raises(export_preset, plate, WORK + "/none", name="--"),
    "version": raises(export_preset, plate, WORK + "/none", version="a b"),
}
wrote_none = not os.path.exists(WORK + "/none")

# Replacing a preset removes the files only it names.
with open(WORK + "/plate/notes.txt", "w") as file:
    file.write("kept")
base.set_source(CT.BaseColor, grey(0.4))
export_preset(plate, WORK + "/plate", overwrite=True)
left = sorted(p for _, _, files in os.walk(WORK + "/plate") for p in files)
base.set_source(CT.BaseColor, image("swatch.png"))
export_preset(plate, WORK + "/plate", overwrite=True)

def damaged(name, change):
    shutil.copytree(WORK + "/plate", WORK + "/" + name)
    change(WORK + "/" + name)
    return raises(ls.insert_smart_material, top(stack), WORK + "/" + name)

def edit(change):
    def run(folder):
        with open(folder + "/smart-preset.json", encoding="utf-8") as file:
            document = json.load(file)
        change(document)
        with open(folder + "/smart-preset.json", "w", encoding="utf-8") as file:
            json.dump(document, file)
    return run

def image_file(folder):
    [name] = os.listdir(folder + "/resources")
    return folder + "/resources/" + name

def overwrite(path):
    with open(path, "wb") as file:
        file.write(b"other bytes")

before = (revision(), snapshot(), stored())
reads = {
    "absent": raises(ls.insert_smart_material, top(stack), WORK + "/nowhere"),
    "image gone": damaged("d1", lambda f: os.remove(image_file(f))),
    "image changed": damaged("d2", lambda f: overwrite(image_file(f))),
    "not JSON": damaged("d3", lambda f: overwrite(f + "/smart-preset.json")),
    "schema": damaged("d4", edit(lambda d: d.update(schema="uzpainter/smart-preset/2"))),
    "unlisted": damaged("d5", edit(lambda d: d.update(resources=[]))),
    "escape": damaged("d6", edit(lambda d: d["resources"][0].update(sha256="../../script"))),
    "colour": damaged("d7", edit(lambda d: d["requires"].update(color_management="ocio"))),
    "node": damaged("d8", edit(lambda d: d["root"].pop("name"))),
}
unchanged = before == (revision(), snapshot(), stored())
stack.remove_channel(CT.Height)
reads["channel"] = raises(ls.insert_smart_material, top(stack), WORK + "/plate")
result = {"writes": writes, "wrote_none": wrote_none, "left": left, "reads": reads,
          "unchanged": unchanged}
"""
        )
    )
    for part in ("writes", "reads"):
        for case, error in result[part].items():
            assert error is not None and error.startswith("ValueError"), (case, error)
    assert result["wrote_none"] and result["unchanged"]
    assert result["left"] == ["notes.txt", "smart-preset.json"]
    assert "Height" in result["reads"]["channel"]


@pytest.mark.usefixtures("images")
def test_keep_size_scales_the_triplanar_details_to_the_mesh(facade: Run) -> None:
    """A material made on one mesh keeps the size of its details on one four times larger. An export
    can state the size, as an OBJ written in metres does not: phase6_portable-materials 1.4."""
    result = ok(
        facade(
            SETUP
            + PRESET
            + """
stack = production()
mesh_maps()
group = native(material(stack))
written = nls.export_smart_preset(group, WORK + "/plate")
size = 100 * written["extent_cm"]
stated = nls.export_smart_preset(group, WORK + "/metres", extent_cm=size)["extent_cm"] / size
no_size = raises(nls.export_smart_preset, group, WORK + "/none", extent_cm=0.0)
project.close()
settings = project.Settings(default_texture_resolution=256, mesh_unit_scale=4.0)
project.create(PLANE, settings=settings)
uzpainter_native.project.set_evaluator_profile("uzp-production-1")
stack = ts.get_active_stack()
at = nls.InsertPosition.from_textureset_stack(uzpainter_native.textureset.get_active_stack())

def scales(folder="plate", **options):
    group = ls.get_node_by_uid(nls.insert_smart_preset(at, f"{WORK}/{folder}", **options).uid())
    [grime, rust, base] = group.sub_layers()
    grunge = rust.mask_effects()[1]
    global larger
    larger = nls.export_smart_preset(native(group), WORK + "/large", overwrite=True)["extent_cm"]
    return [n.get_projection_parameters().uv_transformation.scale[0] for n in (base, grunge)]

result = {"as_made": scales(), "kept": scales(name="Kept", keep_size=True),
          "metres": scales("metres", name="Metres", keep_size=True), "stated": stated,
          "no_size": no_size,
          "ratio": larger / written["extent_cm"],
          "again": nls.insert_smart_preset(at, WORK + "/plate", name="Kept").get_name(),
          "roots": [n.get_name() for n in ls.get_root_layer_nodes(stack)]}
"""
        )
    )
    assert result["as_made"] == [3.0, 2.0]
    assert result["ratio"] > 1.5
    assert result["kept"] == pytest.approx([3.0 * result["ratio"], 2.0 * result["ratio"]])
    assert result["metres"] == pytest.approx([side / 100 for side in result["kept"]])
    assert result["stated"] == 1.0 and "extent_cm" in result["no_size"]
    assert result["roots"] == ["Metres", "Kept", "Rusted Plate, worn", "Layer 1"]


# `painter_layer_stack.py smart` as Assets3D runs it, over the facade.
SCRIPT = """
import dataclasses
def script(CFG):
    CTM = ts.ChannelType.__members__
    stack = ts.get_active_stack()
    for n in ls.get_root_layer_nodes(stack):
        if n.get_name().startswith("SM ") or n.get_name() == "Layer 1":
            ls.delete_node(n)
    def col(rgb):
        return cm.Color(*[v / 255 for v in rgb], color_space=cm.GenericColorSpace.sRGB)
    def find(name):
        return next(r.identifier() for r in resource.search(name) if r.identifier().name == name)
    others = ls.get_root_layer_nodes(stack)
    prev = None
    for L in CFG["layers"]:
        if prev is not None:
            pos = ls.InsertPosition.above_node(prev)
        elif others:
            pos = ls.InsertPosition.below_node(others[-1])
        else:
            pos = ls.InsertPosition.from_textureset_stack(stack)
        node = prev = ls.insert_fill(pos)
        node.set_name("SM " + L["name"])
        keys = (("color", "BaseColor"), ("rough", "Roughness"), ("height", "Height"))
        chans = {CTM[c] for k, c in keys if k in L}
        node.active_channels = chans
        if "color" in L:
            node.set_source(CTM["BaseColor"], col(L["color"]))
        if "rough" in L:
            node.set_source(CTM["Roughness"], cm.Color(L["rough"], L["rough"], L["rough"]))
        if "height" in L:
            raw = {"color_space": cm.GenericColorSpace.Raw}
            node.set_source(CTM["Height"], cm.Color(L["height"], L["height"], L["height"], **raw))
        for ch in chans:
            node.set_opacity(L.get("op", 1.0), ch)
        if "height" in L:
            node.set_blending_mode(ls.BlendingMode.LinearDodge, CTM["Height"])
        if L.get("blend") and "color" in L:
            node.set_blending_mode(ls.BlendingMode.__members__[L["blend"]], CTM["BaseColor"])
        m = L.get("mask")
        if m:
            node.add_mask(ls.MaskBackground.Black)
            pos = ls.InsertPosition.inside_node(node, ls.NodeStack.Mask)
            if m["type"] == "smart_mask":
                ls.insert_smart_mask(pos, find(m["name"]))
            elif m["type"] == "grunge":
                f = ls.insert_fill(pos)
                f.set_source(None, find(m["name"]))
                f.set_projection_mode(ls.ProjectionMode.Triplanar)
                pp = f.get_projection_parameters()
                pp.uv_transformation.scale = [m.get("tiling", 4.0)] * 2
                f.set_projection_parameters(pp)
            if m.get("levels"):
                lv = ls.insert_levels_effect(ls.InsertPosition.inside_node(node, ls.NodeStack.Mask))
                lv.set_parameters(dataclasses.replace(
                    lv.get_parameters(), input_min=m["levels"][0], input_max=m["levels"][1],
                    gamma=m["levels"][2] if len(m["levels"]) > 2 else 1.0, clamp=True))
"""
CONFIG = {
    "layers": [
        {"name": "Base", "color": [122, 56, 52], "rough": 0.45},
        {
            "name": "Rust",
            "color": [88, 20, 28],
            "rough": 0.8,
            "height": 0.03,
            "op": 0.6,
            "blend": "Multiply",
            "mask": {"type": "grunge", "name": "veins", "tiling": 3, "levels": [0.2, 0.7, 1.4]},
        },
        {
            "name": "Clouds",
            "rough": 0.2,
            "mask": {"type": "grunge", "name": "noise_clouds_1", "levels": [0.4, 0.6]},
        },
        {
            "name": "Dirt",
            "color": [26, 12, 14],
            "op": 0.62,
            "mask": {"type": "smart_mask", "name": "Dirt Cavities"},
        },
    ]
}


@pytest.mark.usefixtures("images")
def test_apply_smart_builds_what_the_script_builds(facade: Run) -> None:
    """2.4: the same nodes, parameters and maps as `painter_layer_stack.py smart` through the
    facade, in one revision, below the other root layers; applied again it replaces its own."""
    result = ok(
        facade(
            SETUP
            + PRESET
            + SCRIPT
            + f"CONFIG = json.loads({json.dumps(json.dumps(CONFIG))})\n"
            + """
def fresh():
    stack = production()
    mesh_maps()
    veil = fill_of(top(stack), "Veil", BaseColor=grey(0.5))
    veil.set_opacity(0.25, CT.BaseColor)
    return stack

STATED = {"hardness": 0.800000011920929,
          "projection_3d": {"offset": [0.0] * 3, "rotation": [0.0] * 3, "scale": [1.0] * 3}}

def state(folder):
    keep = ("kind", "name", "slot", "index", "params", "visible")
    nodes = []
    for node in snapshot()["nodes"]:
        params = dict(node["params"])
        projection = (params.get("fill") or {}).get("projection", {})
        if projection.get("params") == STATED:  # the script writes the defaults out
            projection["params"] = {}
        if params.get("mask"):
            params["mask"] = {**params["mask"], "effects": len(params["mask"]["effects"])}
        nodes.append({**{k: node[k] for k in keep}, "params": params})
    return {"nodes": nodes, "maps": maps(folder)}

stack = fresh()
script(CONFIG)
by_script = state("a")
project.close()
stack = fresh()
before = revision()
first = nls.apply_smart(CONFIG)
revisions = revision() - before
native_state = state("b")
second = nls.apply_smart({**CONFIG, "texture_set": ts.all_texture_sets()[0].name()})
again = state("c")
before = revision()
bad = lambda mask: raises(nls.apply_smart, {"layers": [{"name": "x", "rough": 1, "mask": mask}]})
refusals = [bad({"type": "smart_mask", "name": "Moss Cavities"}),
            bad({"type": "paint", "name": "veins"}),
            raises(nls.apply_smart, {"layers": [{"name": "x", "color": [1, 2]}]}),
            raises(nls.apply_smart, {"texture_set": "nowhere", "layers": []})]
result = {"script": by_script, "native": native_state, "again": again, "revisions": revisions,
          "first": first.returned["smart"], "second": second.returned["smart"],
          "refusals": refusals, "unchanged": before == revision()}
"""
        )
    )
    for made, wanted in zip(result["native"]["nodes"], result["script"]["nodes"], strict=True):
        assert made == wanted
    assert result["native"]["maps"] == result["script"]["maps"]
    assert result["again"] == result["script"]
    assert result["revisions"] == 1
    names = ["SM Base", "SM Rust", "SM Clouds", "SM Dirt"]
    assert [layer["name"] for layer in result["first"]["layers"]] == names
    assert result["first"]["roots"] == ["Veil", *reversed(names)]
    assert result["second"]["deleted"] == [
        layer["uid"] for layer in reversed(result["first"]["layers"])
    ]
    assert result["refusals"][0].startswith("UnsupportedProcedural")
    assert all(r.startswith("ValueError") for r in result["refusals"][1:]), result["refusals"]
    assert result["unchanged"]
