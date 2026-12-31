"""The bakes of the production profile `uzp-production-1` (decision 434): the seven mesh maps a
creature needs, baked and bound by UzPainter alone, with ray distances in centimetres on a mesh of
any unit and the count and the picture of the texels whose rays met nothing. An exact project keeps
refusing them.

CPU only. The fixtures are authored here and every expected value is analytic; nothing here states a
reference output."""

from __future__ import annotations

import json
from pathlib import Path
from typing import Any

import numpy as np
import pytest

from tests.python.conftest import Run
from tests.python.test_production_profile import FBX, SETUP, ok, pixels, receipt_of

Quad = tuple[tuple[tuple[float, float], tuple[float, float]], tuple[float, float, float]]

# Appended to the facade's prelude: the low mesh's production project, the settings of a creature's
# bake in centimetres and the bake itself.
BAKE = (
    SETUP
    + """
from uzpainter import baking
from uzpainter_facade import baking as native
M = ts.MeshMapUsage
SEVEN = [M.Normal, M.WorldSpaceNormal, M.ID, M.AO, M.Curvature, M.Position, M.Thickness]

def centimetres(t):
    p = baking.BakingParameters.from_texture_set(t)
    c, a, b, d, e, i = p.common(), *(p.baker(u) for u in (
        M.AO, M.Curvature, M.Thickness, M.Position, M.ID))
    p.set({
        c["LowAsHigh"]: False, c["HipolyMesh"]: "file:///" + WORK + "/high.fbx",
        c["RelativeScale"]: False, c["MaxHeight"]: 0.3, c["MaxDepth"]: 0.8,
        c["OutputSize"]: (8, 8), c["DilationWidth"]: 2,
        a["MaxDistanceRelativeScale"]: False, a["MaxDistance"]: 8.0,
        a["Attenuation"]: a["Attenuation"].enum_value("None"),
        b["MaxDistanceRelativeScale"]: False, b["SamplingRadius"]: 0.5, b["NbSecondary"]: 8,
        b["AutoMinMax"]: False,
        d["MaxDistanceRelativeScale"]: False, d["MaxDistance"]: 10.0, d["NbSecondary"]: 16,
        d["Spread"]: 30.0, d["Distribution"]: d["Distribution"].enum_value("Uniform"),
        d["MaximizeRange"]: d["MaximizeRange"].enum_value("Relative to ray distances"),
        e["Normalization"]: e["Normalization"].enum_value("BBox"),
        i["ColorSource"]: i["ColorSource"].enum_value("Material color")})
    p.set_enabled_bakers(SEVEN)
    return p

def bake(t):
    baking.bake_async(t)
    job = uzpainter_native.jobs.list()[-1]
    report = job.wait()
    uzpainter_native.event.drain()
    return report
"""
)


def geometry(uid: int, quads: list[Quad], unit: float) -> str:
    """Quads extruded along the local y axis from their (x, z) edges, in metres over `unit`; the UVs
    are the local (x, y) moved to [0, 1]."""
    points: list[float] = []
    normals: list[float] = []
    uvs: list[float] = []
    index: list[int] = []
    for edge, normal in quads:
        (x0, z0), (x1, z1) = edge
        corners = [(x0, -0.5, z0), (x1, -0.5, z1), (x1, 0.5, z1), (x0, 0.5, z0)]
        if normal[2] < 0:
            corners.reverse()
        base = len(points) // 3
        for x, y, z in corners:
            points += [x / unit, y / unit, z / unit]
            normals += normal
            uvs += [x + 0.5, y + 0.5]
        index += [base, base + 1, base + 2, -(base + 3) - 1]

    def layer(kind: str, name: str, field: str, values: list[float]) -> str:
        data = ",".join(repr(float(v)) for v in values)
        return (
            f'\t\tLayerElement{kind}: 0 {{\n\t\t\tVersion: 101\n\t\t\tName: "{name}"\n'
            '\t\t\tMappingInformationType: "ByPolygonVertex"\n\t\t\tReferenceInformationType: '
            f'"Direct"\n\t\t\t{field}: *{len(values)} {{\n\t\t\t\ta: {data}\n\t\t\t}}\n\t\t}}\n'
        )

    layers = "".join(
        f'\t\t\tLayerElement:  {{\n\t\t\t\tType: "LayerElement{kind}"\n'
        "\t\t\t\tTypedIndex: 0\n\t\t\t}\n"
        for kind in ("Normal", "UV", "Material")
    )
    data = ",".join(repr(float(v)) for v in points)
    polygons = ",".join(map(str, index))
    return (
        f'\tGeometry: {uid}, "Geometry::g{uid}", "Mesh" {{\n'
        f"\t\tVertices: *{len(points)} {{\n\t\t\ta: {data}\n\t\t}}\n"
        f"\t\tPolygonVertexIndex: *{len(index)} {{\n\t\t\ta: {polygons}\n\t\t}}\n"
        "\t\tGeometryVersion: 124\n"
        + layer("Normal", "", "Normals", normals)
        + layer("UV", "map", "UV", uvs)
        + '\t\tLayerElementMaterial: 0 {\n\t\t\tVersion: 101\n\t\t\tName: ""\n'
        '\t\t\tMappingInformationType: "AllSame"\n\t\t\tReferenceInformationType: '
        '"IndexToDirect"\n\t\t\tMaterials: *1 {\n\t\t\t\ta: 0\n\t\t\t}\n\t\t}\n'
        f"\t\tLayer: 0 {{\n\t\t\tVersion: 100\n{layers}\t\t}}\n\t}}"
    )


def write_fbx(
    path: Path, parts: dict[str, tuple[list[Quad], tuple[int, int, int]]], unit: float
) -> None:
    """One object a part, each with its own material, exported as Blender does: z up in the
    geometry, the object turned -90 degrees about x, `unit` metres a file unit."""
    objects, connections = [], []
    for i, (name, (quads, rgb)) in enumerate(parts.items()):
        g, m, t = 100 + i, 200 + i, 300 + i
        colour = ",".join(repr(c / 255) for c in rgb)
        objects += [
            geometry(g, quads, unit),
            f'\tModel: {m}, "Model::{name}", "Mesh" {{\n\t\tVersion: 232\n\t\tProperties70:  {{\n'
            '\t\t\tP: "Lcl Rotation", "Lcl Rotation", "", "A",-90,0,0\n\t\t}\n\t}',
            f'\tMaterial: {t}, "Material::{name}", "" {{\n\t\tVersion: 102\n'
            '\t\tShadingModel: "lambert"\n\t\tProperties70:  {\n'
            f'\t\t\tP: "DiffuseColor", "Color", "", "A",{colour}\n\t\t}}\n\t}}',
        ]
        connections += [f'\tC: "OO",{m},0', f'\tC: "OO",{g},{m}', f'\tC: "OO",{t},{m}']
    text = FBX.format(objects="\n".join(objects), connections="\n".join(connections))
    text = text.replace(
        '"UnitScaleFactor", "double", "Number", "",1',
        f'"UnitScaleFactor", "double", "Number", "",{unit * 100:g}',
    )
    path.write_text(text, encoding="ascii")


def slope(x0: float, z0: float, x1: float, z1: float) -> Quad:
    """An upper surface from (x0, z0) to (x1, z1), its normal upwards."""
    length = float(np.hypot(x1 - x0, z1 - z0))
    return ((x0, z0), (x1, z1)), (-(z1 - z0) / length, 0.0, (x1 - x0) / length)


def creature(folder: Path, unit: float) -> None:
    """A one metre square and, 0 cm over it, a slab 5 cm thick that ends at x = 0.25 m: a ridge of
    0.25 cm at x = -0.2 m and a groove of 0.5 cm at x = 0 on its top, red left of x = -0.1 m and
    blue right of it. Two materials, two objects."""
    low: list[Quad] = [slope(-0.5, 0.0, 0.5, 0.0)]
    red = [
        slope(-0.6, 0, -0.21, 0),
        slope(-0.21, 0, -0.2, 0.0025),
        slope(-0.2, 0.0025, -0.19, 0),
        slope(-0.19, 0, -0.1, 0),
    ]
    blue = [
        slope(-0.1, 0, -0.01, 0),
        slope(-0.01, 0, 0, -0.005),
        slope(0, -0.005, 0.01, 0),
        slope(0.01, 0, 0.25, 0),
    ]
    for part, (left, right) in ((red, (-0.6, -0.1)), (blue, (-0.1, 0.25))):
        part.append((((left, -0.05), (right, -0.05)), (0.0, 0.0, -1.0)))
    write_fbx(folder / "low.fbx", {"Body": (low, (200, 200, 200))}, unit)
    write_fbx(folder / "high.fbx", {"Shell": (red, (255, 0, 0)), "Core": (blue, (0, 0, 255))}, unit)


@pytest.mark.parametrize("unit", [1.0, 0.01], ids=["metres", "centimetres"])
def test_the_seven_maps_bake_in_centimetres(facade: Run, tmp_path: Path, unit: float) -> None:
    """The same settings give the same maps on the same creature in a file of metres and in one of
    centimetres; its objects are turned, as an export of Blender is. The misses are counted, their
    picture is written, and the maps and settings outlive save and reopen."""
    creature(tmp_path, unit)
    result: dict[str, Any] = ok(
        facade(
            BAKE
            + """
production(mesh=WORK + "/low.fbx")
t = ts.all_texture_sets()[0]
centimetres(t)
report = bake(t)
result = {"set": t.name(), "status": report["status"], "receipts": report["receipts"],
          "bound": [u.name for u in SEVEN if t.get_mesh_map_resource(u) is not None]}
names = {"normal_base": "RGB", "ambient_occlusion": "L", "id": "RGB", "world_space_normals": "RGB",
         "position": "RGB", "curvature": "L", "thickness": "L"}
result["exports"] = {n: write(n, "meshMap", n, c, "passthrough") for n, c in names.items()}
project.save_as(WORK + "/creature.uzp")
project.close()
project.open(WORK + "/creature.uzp")
t = ts.all_texture_sets()[0]
common = baking.BakingParameters.from_texture_set(t).common()
result["reopened"] = [common["MaxHeight"].value(), common["RelativeScale"].value()]
misses = uzpainter_native.baking.misses(t.name())
result["misses"] = {u.name: m for u, m in misses.items()}
uzpainter_native.baking.save_miss_image(t.name(), M.Curvature, WORK + "/misses.png")
result["other"] = raises(uzpainter_native.baking.save_miss_image, t.name(), M.Height,
    WORK + "/none.png")
"""
        )
    )
    assert result["status"] == "Success", result
    assert sorted(result["bound"]) == sorted(
        ["AO", "Curvature", "ID", "Normal", "Position", "Thickness", "WorldSpaceNormal"]
    )
    assert result["reopened"] == [0.3, False]
    maps = {name: pixels(tmp_path / name / "map.png") for name in result["exports"]}
    maps = {k: v[:, :, ::-1].astype(int) if v.ndim == 3 else v.astype(int) for k, v in maps.items()}
    column = {x: int((x + 0.5) * 256) for x in (-0.4, -0.2, -0.15, 0.0, 0.1, 0.4)}

    def near(name: str, x: float, expected: Any, tolerance: int = 1) -> None:
        values = maps[name][16:-16, column[x]]
        assert (np.abs(values - np.asarray(expected)) <= tolerance).all(), (
            name,
            x,
            values[0],
            expected,
        )

    centre = (np.arange(256) + 0.5) / 256
    for x in (-0.4, -0.15, 0.1):
        near("normal_base", x, (128, 128, 255))
        near("world_space_normals", x, (128, 255, 128))
        near("curvature", x, 128)
        near("ambient_occlusion", x, 255, 4)
        # Rays within 15 degrees of straight down through 5 cm of a maximum of 10.
        near("thickness", x, 130, 3)
        near("id", x, (255, 0, 0) if x < -0.1 else (0, 0, 255))
        # The box of the low: x left to right, no height, z against the rows' v.
        assert (np.abs(maps["position"][:, column[x], 0] - 255 * centre[column[x]]) <= 1).all()
        assert (np.abs(maps["position"][:, column[x], 2] - 255 * centre) <= 1).all()
    ridge, groove = (
        slice(column[-0.2], column[-0.2] + 2),
        slice(column[0.0] - 1, column[0.0] + 1),
    )
    assert (maps["curvature"][16:-16, ridge] > 135).all()
    assert (maps["curvature"][16:-16, groove] < 120).all()
    # The left flank of the ridge leans to -x, the right one to +x, in both normal maps.
    left, right = column[-0.2] - 2, column[-0.2] + 1
    for name in ("normal_base", "world_space_normals"):
        assert maps[name][128, left, 0] < 100 and maps[name][128, right, 0] > 156, maps[name][
            128, left : right + 1
        ]
    # Beyond the slab's end every ray misses: neutral values, and black in the ID map.
    for name, neutral in {
        "normal_base": (128, 128, 255),
        "world_space_normals": (128, 255, 128),
        "curvature": 128,
        "ambient_occlusion": 255,
        "thickness": 0,
        "id": (0, 0, 0),
    }.items():
        near(name, 0.4, neutral)
    assert len(result["misses"]) == 7
    picture = pixels(tmp_path / "misses.png")
    assert picture.shape == (256, 256) and picture.dtype == np.uint8
    assert (picture[:, :192] == 0).all() and (picture[:, 192:] == 255).all()
    for record in result["misses"].values():
        assert record["texels"] == 64 * 256 and record["used_texels"] == 256 * 256
    assert result["receipts"][0]["misses"]["texels"] == 64 * 256
    assert result["other"].startswith("ValueError: texture set 'Body' has no Height map")
    uses = [use["what"] for use in receipt_of(result["exports"]["curvature"])["uncertified"]]
    assert any('meshMap "curvature"' in use for use in uses), uses


def test_a_centimetre_value_with_its_relative_switch_on_is_refused(
    facade: Run, tmp_path: Path
) -> None:
    """A distance above the reference program's range is centimetres: with the switch still on it
    would be a multiple of the creature's size, so the bake refuses it by name, before any work."""
    creature(tmp_path, 1.0)
    result = ok(
        facade(
            BAKE
            + """
production(mesh=WORK + "/low.fbx")
t = ts.all_texture_sets()[0]
p = centimetres(t)
p.set({p.common()["RelativeScale"]: True})
result = [raises(baking.bake_async, t)]
p.set({p.common()["RelativeScale"]: False})
thickness = p.baker(M.Thickness)
p.set({thickness["MaxDistanceRelativeScale"]: True})
result.append(raises(baking.bake_async, t))
result.append([u.name for u in SEVEN if t.get_mesh_map_resource(u) is not None])
"""
        )
    )
    assert result[0].startswith(
        "ValueError: MaxHeight = 0.3 is a fraction of the bounding box while"
    )
    assert "set RelativeScale to False" in result[0]
    assert result[1].startswith("ValueError: MaxDistance = 10"), result[1]
    assert result[2] == []


def test_an_exact_project_keeps_its_bake_refusals(facade: Run, tmp_path: Path) -> None:
    creature(tmp_path, 1.0)
    result = ok(
        facade(
            BAKE
            + """
project.create(WORK + "/low.fbx", settings=project.Settings(default_texture_resolution=256))
t = ts.all_texture_sets()[0]
p = baking.BakingParameters.from_texture_set(t)
c, b = p.common(), p.baker(M.Curvature)
result = {"range": raises(p.set, {c["MaxHeight"]: 0.3}),
          "curvature": raises(p.set, {b["NbSecondary"]: 8})}
p.set({c["LowAsHigh"]: True, c["OutputSize"]: (8, 8), c["DilationWidth"]: 0})
for usage in (M.Curvature, M.Position, M.Thickness, M.WorldSpaceNormal, M.ID):
    result[usage.name] = raises(native.start, t, [usage])
result["misses"] = uzpainter_native.baking.misses(t.name())
result["picture"] = raises(uzpainter_native.baking.save_miss_image, t.name(), M.AO,
    WORK + "/none.png")
"""
        )
    )
    assert result["range"].startswith("NotYetSupported: MaxHeight = 0.3 lies outside")
    assert result["curvature"].startswith(
        "NotYetSupported: storing the bake parameters of Curvature"
    )
    for usage in ("Curvature", "Position", "Thickness", "WorldSpaceNormal", "ID"):
        assert result[usage].startswith("NotYetSupported"), (usage, result[usage])
    assert result["misses"] == {}
    assert result["picture"].startswith("ValueError: texture set 'Body' has no AO map")


def test_a_bake_of_one_map_keeps_the_others_receipts(facade: Run, tmp_path: Path) -> None:
    """A later bake of one map replaces that map's misses only: each map answers with the receipt of
    the bake that made it."""
    creature(tmp_path, 1.0)
    result = ok(
        facade(
            BAKE
            + """
production(mesh=WORK + "/low.fbx")
t = ts.all_texture_sets()[0]
p = centimetres(t)
p.set_enabled_bakers([M.Position, M.Curvature])
bake(t)
c = p.common()
p.set({c["LowAsHigh"]: True})
p.set_enabled_bakers([M.Curvature])
bake(t)
result = {u.name: m for u, m in uzpainter_native.baking.misses(t.name()).items()}
"""
        )
    )
    assert result["Position"]["texels"] == 64 * 256 and result["Curvature"]["texels"] == 0
    assert result["Position"]["receipt"] != result["Curvature"]["receipt"]
    assert json.dumps(result)  # plain values: a script may store them


def test_a_model_changed_between_two_bakes_is_read_again(facade: Run, tmp_path: Path) -> None:
    """One session that bakes again after the high file or the low mesh changed gives the maps of a
    session that bakes only that pair."""
    creature(tmp_path, 1.0)
    (tmp_path / "high.fbx").rename(tmp_path / "high-1.fbx")
    write_fbx(tmp_path / "low-1.fbx", {"Body": ([slope(-0.5, 0, 0.5, 0)], (200, 200, 200))}, 1.0)
    write_fbx(tmp_path / "low-2.fbx", {"Body": ([slope(-0.3, 0, 0.5, 0)], (200, 200, 200))}, 1.0)
    ridge = [slope(-0.6, 0, -0.1, 0), slope(-0.1, 0, 0, 0.002), slope(0, 0.002, 0.25, 0)]
    write_fbx(tmp_path / "high-2.fbx", {"Shell": (ridge, (255, 0, 0))}, 1.0)
    script = (
        BAKE
        + """
import shutil
def pair(low, high, folder):
    if project.is_open():
        project.close()
    production(mesh=WORK + f"/low-{low}.fbx")
    again(high, folder)

def again(high, folder):
    shutil.copyfile(WORK + f"/high-{high}.fbx", WORK + "/high.fbx")
    t = ts.all_texture_sets()[0]
    centimetres(t).set_enabled_bakers([M.Normal])
    assert bake(t)["status"] == "Success"
    write(folder, "meshMap", "normal_base", "RGB", "passthrough")

result = None
"""
    )
    for calls in (
        'pair(1, 1, "a"); again(2, "b"); pair(2, 2, "c"); again(1, "d"); pair(1, 1, "e")',
        'pair(2, 1, "alone-d")',
        'pair(2, 2, "alone-c"); pair(1, 2, "alone-b")',
    ):
        ok(facade(script + calls))
    maps = {n: (tmp_path / n / "map.png").read_bytes() for n in "abcde"}
    assert len({maps[n] for n in "abcd"}) == 4
    assert maps["e"] == maps["a"]
    for name in "bcd":
        assert maps[name] == (tmp_path / f"alone-{name}" / "map.png").read_bytes(), name
