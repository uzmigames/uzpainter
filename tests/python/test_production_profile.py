"""The production evaluator profile `uzp-production-1` (decision 433): a project that names it
paints what no recording certifies by UzPainter's own rules (colour selection over the ID map,
Triplanar, smart masks and grunges, the ID bake by material colour, mesh maps written as bound), and
every export receipt lists each such use as `uncertified`. Any other project keeps refusing them.

CPU only. Expected values are UzmiGames' own; nothing here states a reference output."""

from __future__ import annotations

import hashlib
import json
import subprocess
from pathlib import Path
from typing import Any

import cv2
import numpy as np
import pytest
from jsonschema import Draft202012Validator

from tests.python.conftest import FACADE_PRELUDE, REPO_ROOT, Run

PROFILE = "uzp-production-1"
# Appended to the facade's prelude: a production project, images and the export of BaseColor.
SETUP = f"""
def production(resolution=256, mesh=PLANE):
    project.create(mesh, settings=project.Settings(default_texture_resolution=resolution))
    uzpainter_native.project.set_evaluator_profile({PROFILE!r})
    return ts.get_active_stack()

def bind(usage, name):
    image = resource.import_project_resource(WORK + "/" + name, resource.Usage.TEXTURE)
    t = ts.all_texture_sets()[0]
    t.set_mesh_map_resource(ts.MeshMapUsage.__members__[usage], image.identifier())

def grey(v):
    return cm.Color(v, v, v)

def write(folder, kind="documentMap", name="roughness", letters="L", padding="infinite", size=8):
    channels = [{{"destChannel": c, "srcChannel": c, "srcMapType": kind, "srcMapName": name}}
                for c in letters]
    files = export.export_project_textures({{
        "exportShaderParams": False, "exportPath": WORK + "/" + folder, "defaultExportPreset": "p",
        "exportPresets": [{{"name": "p", "maps": [{{"fileName": "map", "channels": channels}}]}}],
        "exportList": [{{"rootPath": ts.all_texture_sets()[0].name()}}],
        "exportParameters": [{{"parameters": {{"fileFormat": "png", "bitDepth": "8",
                                            "sizeLog2": size,
                                            "paddingAlgorithm": padding, "dithering": False}}}}]}})
    assert files.status == export.ExportStatus.Success, files.message
    return uzpainter_native.jobs.list()[-1].wait()["receipt"]

def white_over_black(stack):
    # Roughness 0 below; a fill of roughness 1 above it, whose mask the caller adds.
    for value in (0.0, 1.0):
        fill = ls.insert_fill(top(stack))
        fill.active_channels = {{CT.Roughness}}
        fill.set_source(CT.Roughness, grey(value))
    fill.add_mask(ls.MaskBackground.Black)
    return fill, ls.InsertPosition.inside_node(fill, ls.NodeStack.Mask)
"""


def ok(report: dict[str, Any]) -> Any:
    assert report["status"] == "ok", report.get("error", {}).get("traceback", report)
    return report["result"]


def receipt_of(path: str) -> dict[str, Any]:
    receipt: dict[str, Any] = json.loads(Path(path).read_text(encoding="utf-8"))
    schema = json.loads((REPO_ROOT / "src/export/schema/receipt.schema.json").read_text())
    Draft202012Validator(schema).validate(receipt)
    return receipt


def pixels(path: Path) -> np.ndarray[Any, Any]:
    image: np.ndarray[Any, Any] | None = cv2.imread(str(path), cv2.IMREAD_UNCHANGED)
    assert image is not None, path
    return image


def id_map(folder: Path) -> None:
    """Two flat regions, red left of column 128 and blue from it on."""
    image = np.zeros((256, 256, 3), np.uint8)
    image[:, :128, 2] = 255
    image[:, 128:, 0] = 255
    assert cv2.imwrite(str(folder / "id.png"), image)


def shape_maps(folder: Path) -> None:
    """A dark, concave band across the middle of an otherwise open, flat surface."""
    band = np.exp(-(((np.arange(256) - 127.5) / 12.0) ** 2))[:, None].repeat(256, 1)
    for name, values in (("ao", 1 - 0.7 * band), ("curvature", 0.5 - 0.3 * band)):
        assert cv2.imwrite(str(folder / f"{name}.png"), np.round(values * 65535).astype(np.uint16))


def test_an_exact_project_keeps_refusing_what_production_paints(facade: Run) -> None:
    result = ok(
        facade(
            SETUP
            + """
stack = create()
fill, at = white_over_black(stack)
grunge = ls.insert_fill(at)
result = {
    "profile": uzpainter_native.project.evaluator_profile(),
    "registered": uzpainter_native.project.evaluator_profiles(),
    "mask": raises(resource.search, "Dirt Cavities"),
    "grunge": raises(resource.search, "grunge_leaks"),
    "selection": raises(ls.insert_color_selection_effect, at),
    "unknown": raises(uzpainter_native.project.set_evaluator_profile, "uzp-production-0"),
}
"""
        )
    )
    assert result["profile"] != PROFILE and PROFILE in result["registered"]
    assert result["mask"].startswith("NotYetSupported"), result["mask"]
    assert result["grunge"].startswith("NotYetSupported"), result["grunge"]
    assert "NotYetSupported" in result["selection"], result["selection"]
    assert result["unknown"].startswith("ValueError: no evaluator profile")


def test_a_colour_selection_paints_its_region_only(facade: Run, tmp_path: Path) -> None:
    """The mask of a region is its ID colour, sharp at hardness 1; the receipt names the rule."""
    id_map(tmp_path)
    result = ok(
        facade(
            SETUP
            + """
import dataclasses
stack = production()
bind("ID", "id.png")
fill, at = white_over_black(stack)
node = ls.insert_color_selection_effect(at)
wanted = dataclasses.replace(node.get_parameters(), colors=[cm.Color(1.0, 0.0, 0.0)],
                             tolerance=0.05, hardness=1.0, output_value=1.0)
node.set_parameters(wanted)
read = node.get_parameters()
exact = [p for p in uzpainter_native.project.evaluator_profiles() if p != "uzp-production-1"]
result = {"receipt": write("out"), "tolerance": read.tolerance, "colours": len(read.colors),
          "leave": raises(uzpainter_native.project.set_evaluator_profile, exact[0])}
"""
        )
    )
    assert result["tolerance"] == pytest.approx(0.05) and result["colours"] == 1
    assert result["leave"].startswith("NotYetSupported"), result["leave"]
    image = pixels(tmp_path / "out" / "map.png")
    assert (image[:, :127] == 255).all() and (image[:, 129:] == 0).all()
    receipt = receipt_of(result["receipt"])
    assert receipt["evaluator_profile"] == PROFILE
    assert receipt["uncertified"] and all(use["what"] for use in receipt["uncertified"])


@pytest.mark.parametrize("name", ["Dirt Cavities", "Occlusion Strong", "Edges Uber", "Water Drips"])
def test_a_smart_mask_name_paints_the_own_mask(facade: Run, tmp_path: Path, name: str) -> None:
    shape_maps(tmp_path)
    result = ok(
        facade(
            SETUP
            + f"""
stack = production()
bind("AO", "ao.png")
bind("Curvature", "curvature.png")
fill, at = white_over_black(stack)
found = [r for r in resource.search({name!r}) if r.identifier().name == {name!r}]
nodes = ls.insert_smart_mask(at, found[0].identifier())
result = {{"type": str(found[0].type()), "found": len(found), "nodes": len(nodes),
          "receipts": [write("a"), write("b")]}}
"""
        )
    )
    assert (result["type"], result["found"], result["nodes"]) == ("Type.SMART_MASK", 1, 1)
    first, second = (pixels(tmp_path / folder / "map.png") for folder in "ab")
    np.testing.assert_array_equal(first, second)
    band, open_surface = first[120:136].mean(), np.r_[first[:64], first[-64:]].mean()
    if name in ("Dirt Cavities", "Occlusion Strong"):
        assert band > open_surface + 60
    if name == "Edges Uber":
        assert band < open_surface
    assert receipt_of(result["receipts"][0])["uncertified"]


@pytest.mark.parametrize(
    ("name", "first_version"),
    [
        ("Dirt Cavities", "6eeca55fa5656a9fc6ccf9030514ecaf9bf725ba6dc1584f2bd8ca94ea67274b"),
        ("Edges Uber", "4b7e47203be8b21cee2ad465757b0700ff135d63daa6212b85a9bb4b5d1bd299"),
        ("Occlusion Strong", "6e8af8df7b354c836592532558e98904dd49759851baa2a851ea93ad0f49aa8d"),
    ],
)
def test_a_mask_name_gives_the_newest_version_and_an_older_one_paints_as_before(
    facade: Run, tmp_path: Path, name: str, first_version: str
) -> None:
    """A project painted with version 1 keeps its texels: `first_version` is their SHA-256."""
    shape_maps(tmp_path)
    mask_id = name.lower().replace(" ", "-")
    result = ok(
        facade(
            SETUP
            + f"""
stack = production()
bind("AO", "ao.png")
bind("Curvature", "curvature.png")
fill, at = white_over_black(stack)
found = resource.search({name!r})[0]
newest = ls.insert_smart_mask(at, found.identifier())[0]
write("newest")
ls.delete_node(newest)
old = "uzasset://production-mask/{mask_id}@1"
uzpainter_native.layerstack.insert_production_mask(at._native(), old)
write("first")
result = {{"url": found.asset_url()}}
"""
        )
    )
    assert result["url"] == f"uzasset://production-mask/{mask_id}@2"
    newest, first = (pixels(tmp_path / folder / "map.png") for folder in ("newest", "first"))
    assert hashlib.sha256(first.tobytes()).hexdigest() == first_version
    assert (newest != first).any()


@pytest.mark.parametrize(
    "name", ["grunge_dirt_large", "grunge_humidity", "grunge_leaks", "veins", "veiny"]
)
def test_a_grunge_name_paints_the_own_pattern_in_triplanar(
    facade: Run, tmp_path: Path, name: str
) -> None:
    result = ok(
        facade(
            SETUP
            + f"""
stack = production()
fill, at = white_over_black(stack)
grunge = ls.insert_fill(at)
grunge.set_source(None, resource.search({name!r})[0].identifier())
def tile(scale):
    grunge.set_projection_mode(ls.ProjectionMode.Triplanar)
    p = grunge.get_projection_parameters()
    p.uv_transformation.scale = [scale, scale]
    grunge.set_projection_parameters(p)
    return list(grunge.get_projection_parameters().uv_transformation.scale)
result = {{"scale": tile(1), "one": write("one"), "again": write("again")}}
result["scale2"] = tile(2)
result["two"] = write("two")
"""
        )
    )
    assert (result["scale"], result["scale2"]) == ([1, 1], [2, 2])
    one, again, two = (
        pixels(tmp_path / folder / "map.png").astype(int) for folder in ("one", "again", "two")
    )
    assert (one == again).all() and one.std() > 5 and one.max() - one.min() > 60
    # Twice the scale repeats the pattern: its halves along each side are equal.
    assert np.abs(two[:, :128] - two[:, 128:]).mean() < 1.5
    assert np.abs(two - one).mean() > 2
    assert receipt_of(result["one"])["uncertified"]


FBX = """; FBX 7.4.0 project file
FBXHeaderExtension:  {{
	FBXHeaderVersion: 1003
	FBXVersion: 7400
}}
GlobalSettings:  {{
	Version: 1000
	Properties70:  {{
		P: "UpAxis", "int", "Integer", "",1
		P: "UpAxisSign", "int", "Integer", "",1
		P: "FrontAxis", "int", "Integer", "",2
		P: "FrontAxisSign", "int", "Integer", "",1
		P: "CoordAxis", "int", "Integer", "",0
		P: "CoordAxisSign", "int", "Integer", "",1
		P: "UnitScaleFactor", "double", "Number", "",1
	}}
}}
Objects:  {{
{objects}
}}
Connections:  {{
{connections}
}}
"""


def two_materials(path: Path, colours: list[tuple[float, float, float]]) -> None:
    """The plane fixture cut in two at x = 0, each half with its own material's diffuse colour."""
    objects, connections = [], []
    for i, (rgb, (left, right)) in enumerate(zip(colours, ((-10, 0), (0, 10)), strict=True)):
        g, m, t = 100 + i, 200 + i, 300 + i
        points = ",".join(
            str(v)
            for x, z in ((left, 10), (right, 10), (right, -10), (left, -10))
            for v in (x, 0, z)
        )
        objects.append(
            f'\tGeometry: {g}, "Geometry::half{i}", "Mesh" {{\n'
            f"\t\tVertices: *12 {{\n\t\t\ta: {points}\n\t\t}}\n"
            "\t\tPolygonVertexIndex: *4 {\n\t\t\ta: 0,1,2,-4\n\t\t}\n\t\tGeometryVersion: 124\n"
            '\t\tLayerElementNormal: 0 {\n\t\t\tVersion: 101\n\t\t\tName: ""\n'
            '\t\t\tMappingInformationType: "ByPolygonVertex"\n\t\t\tReferenceInformationType: '
            '"Direct"\n\t\t\tNormals: *12 {\n\t\t\t\ta: 0,1,0,0,1,0,0,1,0,0,1,0\n\t\t\t}\n\t\t}\n'
            '\t\tLayerElementMaterial: 0 {\n\t\t\tVersion: 101\n\t\t\tName: ""\n'
            '\t\t\tMappingInformationType: "AllSame"\n\t\t\tReferenceInformationType: '
            '"IndexToDirect"\n\t\t\tMaterials: *1 {\n\t\t\t\ta: 0\n\t\t\t}\n\t\t}\n'
            "\t\tLayer: 0 {\n\t\t\tVersion: 100\n\t\t\tLayerElement:  {\n"
            '\t\t\t\tType: "LayerElementNormal"\n\t\t\t\tTypedIndex: 0\n\t\t\t}\n'
            '\t\t\tLayerElement:  {\n\t\t\t\tType: "LayerElementMaterial"\n'
            "\t\t\t\tTypedIndex: 0\n\t\t\t}\n\t\t}\n\t}"
        )
        objects.append(f'\tModel: {m}, "Model::half{i}", "Mesh" {{\n\t\tVersion: 232\n\t}}')
        r, green, b = rgb
        objects.append(
            f'\tMaterial: {t}, "Material::half{i}", "" {{\n\t\tVersion: 102\n'
            '\t\tShadingModel: "lambert"\n\t\tProperties70:  {\n'
            f'\t\t\tP: "DiffuseColor", "Color", "", "A",{r},{green},{b}\n\t\t}}\n\t}}'
        )
        connections += [f'\tC: "OO",{m},0', f'\tC: "OO",{g},{m}', f'\tC: "OO",{t},{m}']
    text = FBX.format(objects="\n".join(objects), connections="\n".join(connections))
    path.write_text(text, encoding="ascii")


def test_a_raw_height_bitmap_is_not_signed(facade: Run, tmp_path: Path) -> None:
    """Height exports (h + 1) / 2. A bitmap in the channel's default space spans [-1, 1] and gives
    its own codes back; in Raw its codes are the height, [0, 1], and the receipt says so."""
    image = np.full((256, 256), 63, np.uint8)
    image[:, 128:] = 191
    assert cv2.imwrite(str(tmp_path / "h.png"), image)
    result = ok(
        facade(
            SETUP
            + """
stack = production()
fill = ls.insert_fill(top(stack))
fill.active_channels = {CT.Height}
image = resource.import_project_resource(WORK + "/h.png", resource.Usage.TEXTURE)
source = fill.set_source(CT.Height, image.identifier())
result = {"default": str(source.get_color_space()), "signed": write("signed", name="height")}
source.set_color_space(cm.GenericColorSpace.Raw)
result["raw"] = write("raw", name="height")
"""
        )
    )
    assert result["default"] == "DataColorSpace.DataSigned"
    columns = [(63, 191), (159, 223)]
    for folder, (left, right) in zip(("signed", "raw"), columns, strict=True):
        written = pixels(tmp_path / folder / "map.png")
        assert (written[:, :128] == left).all() and (written[:, 128:] == right).all(), folder
    assert not receipt_of(result["signed"]).get("uncertified")
    uses = [use["what"] for use in receipt_of(result["raw"])["uncertified"]]
    assert uses == ["a Raw or Data bitmap on Height, read as [0, 1]"]


def test_an_opacity_bitmap_starts_as_data(facade: Run, tmp_path: Path) -> None:
    """A bitmap on a channel that holds no colour starts in the Data space and gives its codes back.
    The default template has no Opacity: the value under the layers is the one recorded for the
    channel on other templates, 1, and the receipt says so."""
    image = np.full((256, 256), 255, np.uint8)
    image[:, 128:] = 60
    assert cv2.imwrite(str(tmp_path / "cut.png"), image)
    result = ok(
        facade(
            SETUP
            + """
stack = production()
stack.add_channel(CT.Opacity, ts.ChannelFormat.L8)
fill = ls.insert_fill(top(stack))
fill.active_channels = {CT.Opacity}
fill.set_source(CT.Opacity, grey(0.0))
fill.set_opacity(0.0, CT.Opacity)
write("empty", name="opacity")
fill.set_opacity(1.0, CT.Opacity)
image = resource.import_project_resource(WORK + "/cut.png", resource.Usage.TEXTURE)
source = fill.set_source(CT.Opacity, image.identifier())
result = [str(source.get_color_space()), *map(str, source.list_available_color_spaces())]
source.set_color_space(cm.GenericColorSpace.Raw)
result.append(write("maps", name="opacity"))
"""
        )
    )
    data = ["DataColorSpace.Data", "DataColorSpace.DataSigned"]
    assert result[:-1] == [data[0], "GenericColorSpace.Raw", *data]
    assert (pixels(tmp_path / "empty" / "map.png") == 255).all()
    assert [use["what"] for use in receipt_of(result[-1])["uncertified"]] == [
        "the base value of the channel Opacity, recorded on other templates only (decision 433)"
    ]
    assert np.array_equal(pixels(tmp_path / "maps" / "map.png"), image)


def test_infinite_padding_leaves_the_mesh_maps_gutter_alone(facade: Run, tmp_path: Path) -> None:
    """A mesh whose UVs fill the left half of the tile. A channel is padded over the right half; a
    mesh map is written as bound there; and the combined normal takes the bound normal where the
    bake dilated it and a flat mesh where it wrote nothing, code 0 in every component. The paint
    has no relief here: an empty Height is flat in the gutter too."""
    corners = ((0, 0), (1, 0), (1, 1), (0, 1))
    lines = [f"v {x} {y} 0" for x, y in corners] + [f"vt {x / 2} {y}" for x, y in corners]
    (tmp_path / "half.obj").write_text("\n".join([*lines, "vn 0 0 1", "f 1/1/1 2/2/1 3/3/1 4/4/1"]))
    ao = np.full((256, 256), 200, np.uint8)
    ao[:, 128:] = 40
    assert cv2.imwrite(str(tmp_path / "ao.png"), ao)
    normal = np.zeros((256, 256, 3), np.uint16)
    normal[:, :160] = (56000, 32768, 45000)  # blue, green, red: a tilt to +x
    assert cv2.imwrite(str(tmp_path / "normal.png"), normal)
    result = ok(
        facade(
            SETUP
            + """
stack = production(mesh=WORK + "/half.obj")
bind("AO", "ao.png")
bind("Normal", "normal.png")
fill = ls.insert_fill(top(stack))
fill.active_channels = {CT.Roughness}
fill.set_source(CT.Roughness, grey(0.5))
write("roughness")
normal = write("normal", "virtualMap", "Normal_OpenGL", "RGB")
result = [normal, write("ao", "meshMap", "ambient_occlusion")]
"""
        )
    )
    assert np.unique(pixels(tmp_path / "roughness" / "map.png")).size == 1
    assert np.array_equal(pixels(tmp_path / "ao" / "map.png"), ao)
    written = pixels(tmp_path / "normal" / "map.png").astype(int)
    assert (written[:, :160] == written[0, 0]).all() and written[0, 0, 2] > 160
    assert (np.abs(written[:, 160:] - (255, 128, 128)) <= 1).all()
    for receipt, start in zip(
        result,
        ("the combined normal of a Height", 'the meshMap "ambient_occlusion" written as bound'),
        strict=True,
    ):
        assert [use["what"].startswith(start) for use in receipt_of(receipt)["uncertified"]] == [
            True
        ]


def test_a_paint_exports_at_any_size(facade: Run, tmp_path: Path) -> None:
    """A set of 256 written at 128 and 512: the set evaluated at that size, with its own islands and
    padding, and the bound maps resampled to it. The relief keeps its slope, so the normal of a
    ramp (columns 48 to 64) is the same at the three sizes; a painted value and a mesh map keep
    their codes."""
    corners = ((0, 0), (1, 0), (1, 1), (0, 1))
    lines = [f"v {x} {y} 0" for x, y in corners] + [f"vt {x / 2} {y}" for x, y in corners]
    (tmp_path / "half.obj").write_text("\n".join([*lines, "vn 0 0 1", "f 1/1/1 2/2/1 3/3/1 4/4/1"]))
    ramp = np.round(np.clip((np.arange(256) - 47.5) / 16, 0, 1) * 65535).astype(np.uint16)
    assert cv2.imwrite(str(tmp_path / "ramp.png"), ramp[None, :].repeat(256, 0))
    ao = np.full((256, 256), 200, np.uint8)
    ao[:, 128:] = 40
    assert cv2.imwrite(str(tmp_path / "ao.png"), ao)
    normal = np.zeros((256, 256, 3), np.uint16)
    normal[:, :160] = (56000, 32768, 45000)  # blue, green, red: a tilt to +x
    assert cv2.imwrite(str(tmp_path / "normal.png"), normal)
    receipts = ok(
        facade(
            SETUP
            + """
stack = production(mesh=WORK + "/half.obj")
bind("AO", "ao.png")
bind("Normal", "normal.png")
fill = ls.insert_fill(top(stack))
fill.active_channels = {CT.Roughness, CT.Height}
fill.set_source(CT.Roughness, grey(0.5))
image = resource.import_project_resource(WORK + "/ramp.png", resource.Usage.TEXTURE)
fill.set_source(CT.Height, image.identifier()).set_color_space(cm.GenericColorSpace.Raw)
result = []
for size in (7, 8, 9):
    result.append(write(f"roughness{size}", size=size))
    result.append(write(f"ao{size}", "meshMap", "ambient_occlusion", size=size))
    result.append(write(f"normal{size}", "virtualMap", "Normal_OpenGL", "RGB", size=size))
"""
        )
    )
    assert len({receipt_of(receipt)["backend"] for receipt in receipts}) == 1
    flat, slope = pixels(tmp_path / "normal8" / "map.png").astype(int)[100, [20, 56]]
    assert slope[2] < flat[2] - 10  # the ramp rises to +x
    for size in (7, 8, 9):
        width = 1 << size
        roughness = pixels(tmp_path / f"roughness{size}" / "map.png")
        # 0.5 is between two codes; the write rule takes the lower one (`arith::WriteUnorm`).
        assert roughness.shape == (width, width) and np.unique(roughness).tolist() == [127]
        occlusion = pixels(tmp_path / f"ao{size}" / "map.png")
        assert occlusion.shape == (width, width)
        # A resampled map repeats, so its first and last columns mix the two sides.
        assert (occlusion[:, 2 : width // 2 - 2] == 200).all()
        assert (occlusion[:, width // 2 + 2 : -2] == 40).all()
        written = pixels(tmp_path / f"normal{size}" / "map.png").astype(int)
        assert written.shape == (width, width, 3)
        for expected, first, last in ((flat, 8, 40), (slope, 54, 58)):
            part = written[:, first * width // 256 : last * width // 256]
            assert (np.abs(part - expected) <= 1).all(), (size, part[9, 0], expected)
        # The bake wrote nothing from column 160 on: flat there, and no dark line where it ends.
        assert (np.abs(written[:, 170 * width // 256 : -2] - (255, 128, 128)) <= 1).all()
        assert (written[:, width // 2 :, 0] >= flat[0] - 2).all()


def test_a_production_export_stays_on_the_cpu(pyapi_runner: Path, tmp_path: Path) -> None:
    """A production project's sources are computed on the CPU, minutes of work at 4096 px, so its
    export takes the CPU lane even where the host would export on the GPU: the script runs without
    the fixture that disables the device."""
    script = tmp_path / "script.py"
    script.write_text(
        FACADE_PRELUDE
        + SETUP
        + """
stack = production()
white_over_black(stack)
result = write("maps")
""",
        encoding="utf-8",
    )
    process = subprocess.run(
        [str(pyapi_runner), str(script), str(tmp_path)],
        capture_output=True,
        text=True,
        encoding="utf-8",
        timeout=600,
        check=False,
    )
    line = next(part for part in process.stdout.splitlines() if part.startswith("UZP_JSON:"))
    receipt = receipt_of(ok(json.loads(line.removeprefix("UZP_JSON:"))))
    assert receipt["backend"] == "cpu"


def test_the_id_bake_writes_each_high_material_s_diffuse_colour(
    facade: Run, tmp_path: Path
) -> None:
    """Each texel holds round(255 x the DiffuseColor of the high material it hits), and the map
    passes through an export with `passthrough` padding as it is bound."""
    two_materials(tmp_path / "high.fbx", [(1.0, 0.745098, 0.54902), (0.0, 0.0, 1.0)])
    result = ok(
        facade(
            SETUP
            + """
from uzpainter import baking
production()
t = ts.all_texture_sets()[0]
p = baking.BakingParameters.from_texture_set(t)
c, i = p.common(), p.baker(ts.MeshMapUsage.ID)
p.set({c["LowAsHigh"]: False, c["HipolyMesh"]: "file:///" + WORK + "/high.fbx",
       c["RelativeScale"]: True, c["MaxHeight"]: 0.05, c["MaxDepth"]: 0.05,
       c["OutputSize"]: (8, 8), c["DilationWidth"]: 4,
       i["ColorSource"]: i["ColorSource"].enum_value("Material color")})
p.set_enabled_bakers([ts.MeshMapUsage.ID])
baking.bake_async(t)
for job in uzpainter_native.jobs.list():
    job.wait()
uzpainter_native.event.drain()
bound = t.get_mesh_map_resource(ts.MeshMapUsage.ID)
result = {"bound": bound is not None,
          "receipt": write("out", "meshMap", "id", "RGB", "passthrough")}
"""
        )
    )
    assert result["bound"] is True
    image = pixels(tmp_path / "out" / "map.png")[:, :, ::-1]
    assert (image[:, :128] == (255, 190, 140)).all() and (image[:, 128:] == (0, 0, 255)).all()
    uses = [use["what"] for use in receipt_of(result["receipt"])["uncertified"]]
    assert any('meshMap "id"' in use for use in uses), uses


def test_an_exact_project_writes_no_id_map(facade: Run, tmp_path: Path) -> None:
    id_map(tmp_path)
    result = ok(
        facade(
            SETUP
            + """
create()
bind("ID", "id.png")
result = raises(write, "out", "meshMap", "id", "RGB")
"""
        )
    )
    assert "exporting the meshMap" in result, result


def test_saving_never_replaces_another_program_s_file(facade: Run, tmp_path: Path) -> None:
    """A pipeline script that names its reference project keeps it (a reference project is HDF5)."""
    painter = tmp_path / "creature.spp"
    painter.write_bytes(b"\x89HDF\r\n\x1a\n" + bytes(range(256)))
    before = hashlib.sha256(painter.read_bytes()).hexdigest()
    result = ok(
        facade(
            SETUP
            + """
production()
refused = raises(project.save_as, WORK + "/creature.spp", project.ProjectSaveMode.Full)
project.save_as(WORK + "/own.spp", project.ProjectSaveMode.Full)
result = [refused, os.path.exists(WORK + "/own.spp")]
"""
        )
    )
    assert "is not a UzPainter project" in result[0], result[0]
    assert result[1] is True
    assert hashlib.sha256(painter.read_bytes()).hexdigest() == before
