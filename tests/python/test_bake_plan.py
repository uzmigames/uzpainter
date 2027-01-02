"""`UzPainter.exe bake` (`src/bake/BAKE.md`): the mesh maps of a texture set from one plan.

The low is a square in four strips, `a` to `d`, each a quarter of the sheet; under every strip the
high has a plate of known colour and depth, so each texel's colour follows from the plan."""

from __future__ import annotations

import json
import os
import subprocess
from collections.abc import Callable
from pathlib import Path
from typing import Any

import numpy as np
import pytest

from tests.mesh.mesh_fixtures import GltfNode, Primitive, gltf_document, write_glb
from tests.python.conftest import FACADE_PRELUDE
from tests.python.test_bake_on_card import CARD, PROCESSOR
from tests.python.test_production_bake import BAKE, creature
from tests.python.test_production_profile import pixels
from tests.python.test_pyapi_cli import painter  # noqa: F401

SIZE = 128
STRIP = SIZE // 4
TEXELS = STRIP * SIZE  # of a strip
SKIN, BONE, CLOTH, NONE = (230, 150, 140), (40, 50, 110), (0, 220, 30), (0, 0, 0)
COLOURS = {"Skin": SKIN, "Bone": BONE, "Cloth": CLOTH}
# The strip and the height over it, in centimetres, of each plate of the high.
PLATES = [
    ("Skin", 0, -0.5),
    ("Skin", 1, -2.0),
    ("Bone", 2, -2.0),
    ("Cloth", 3, 0.5),
    ("Skin", 3, -2.0),
]
Bake = Callable[..., dict[str, Any]]


def plate(strip: int, height: float, material: int, edge: float = 0.5) -> Primitive:
    """A strip of the square, `height` centimetres over it, seen from above."""
    x0, x1 = 0.25 * strip - 0.5, 0.25 * strip - 0.25
    corners = [(x0, -edge), (x0, edge), (x1, edge), (x1, -edge)]
    return Primitive(
        positions=[(x, height / 100, z) for x, z in corners],
        indices=[0, 1, 2, 0, 2, 3],
        normals=[(0.0, 1.0, 0.0)] * 4,
        uvs=[(x + 0.5, z + 0.5) for x, z in corners],
        material=material,
    )


def write(path: Path, plates: list[Primitive], colours: dict[str, tuple[int, int, int]]) -> None:
    document, blob = gltf_document([plates], [GltfNode(path.stem, mesh=0)], list(colours), [0])
    for material, rgb in zip(document["materials"], colours.values(), strict=True):
        factor = [c / 255 for c in rgb]
        material["pbrMetallicRoughness"] = {"baseColorFactor": [*factor, 1.0]}
    write_glb(path, document, blob)


def shown(maps: Path) -> list[tuple[int, ...]]:
    """The one colour of each strip of the ID map."""
    image = pixels(maps / "Test_ID.png")[..., ::-1]
    out = []
    for s in range(4):
        colours = np.unique(image[:, s * STRIP : (s + 1) * STRIP].reshape(-1, 3), axis=0)
        assert len(colours) == 1, (s, colours)
        out.append(tuple(int(c) for c in colours[0]))
    return out


@pytest.fixture
def bake(painter: Path, tmp_path: Path) -> Bake:  # noqa: F811
    """Bakes the strips with the keys given over a plan of the ID and AO maps: the report, or with
    `fails` what the command said."""
    write(tmp_path / "low.glb", [plate(s, 0.0, 0) for s in range(4)], {"Body": (200, 200, 200)})
    names = list(COLOURS)
    high = [plate(strip, height, names.index(m), 0.6) for m, strip, height in PLATES]
    write(tmp_path / "high.glb", high, COLOURS)
    layers = [{"material": name, "rgb": list(rgb)} for name, rgb in COLOURS.items()]
    (tmp_path / "legend.json").write_text(json.dumps({"layers": layers}), encoding="utf-8")
    parts = {
        "schema": "uzpainter/uv-parts/1",
        "parts": [{"name": name, "material": "Skin"} for name in "abcd"],
        "face_part": [s for s in range(4) for _ in range(2)],
    }
    (tmp_path / "parts.json").write_text(json.dumps(parts), encoding="utf-8")

    def go(out: str, *more: str, fails: bool = False, **keys: Any) -> dict[str, Any]:
        plan = {
            "schema": "uzpainter/bake/1",
            "name": "Test",
            "mesh": "low.glb",
            "high": "high.glb",
            "rays_cm": [1, 3],
            "size": SIZE,
            "maps": ["ID", "AO"],
            "padding": 0,
            "ao": {"distance_cm": 0.1, "rays": 8},
        } | keys
        (tmp_path / "plan.json").write_text(json.dumps(plan), encoding="utf-8")
        process = subprocess.run(
            [
                str(painter),
                "bake",
                str(tmp_path / "plan.json"),
                "--out",
                str(tmp_path / out),
                *more,
            ],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=300,
            check=False,
        )
        assert process.returncode == (1 if fails else 0), process.stdout + process.stderr
        if fails:
            assert not (tmp_path / out).exists()
            return {"said": process.stderr}
        report: dict[str, Any] = json.loads(process.stdout)
        written = json.loads((tmp_path / out / "Test_bake.json").read_text(encoding="utf-8"))
        assert written == report
        return report

    return go


def test_a_longer_ray_serves_what_the_shorter_one_missed(bake: Bake, tmp_path: Path) -> None:
    report = bake("out")
    assert shown(tmp_path / "out") == [SKIN, SKIN, BONE, CLOTH]
    assert [ray["texels"] for ray in report["rays"]] == [2 * TEXELS, 2 * TEXELS]
    assert (report["hit_fraction"], report["hit_fraction_first_ray"]) == (1.0, 0.5)
    assert report["regions_missing"] == [] and "parts" not in report

    report = bake("short", rays_cm=[1])
    assert shown(tmp_path / "short") == [SKIN, NONE, NONE, CLOTH]
    assert report["without_hit"] == 2 * TEXELS and report["regions_missing"] == ["Bone"]
    ao = pixels(tmp_path / "short" / "Test_AO.png")
    assert (ao[:, :STRIP] == 65535).all() and (ao[:, STRIP : 3 * STRIP] == 0).all()


def test_a_triangle_without_area_in_the_uv_changes_no_texel(bake: Bake, tmp_path: Path) -> None:
    """Its corners have no tangent of their own, which the normal map needs; it covers no texel."""
    assert bake("plain", maps=["Normal", "ID"])["triangles_without_uv_area"] == 0
    strips = [plate(s, 0.0, 0) for s in range(4)]
    point = Primitive(
        positions=[(0.6, 0.0, 0.0), (0.6, 0.0, 0.1), (0.7, 0.0, 0.0)],
        indices=[0, 1, 2],
        normals=[(0.0, 1.0, 0.0)] * 3,
        uvs=[(0.5, 0.5)] * 3,
        material=0,
    )
    write(tmp_path / "low.glb", [*strips, point], {"Body": (200, 200, 200)})
    assert bake("with", maps=["Normal", "ID"])["triangles_without_uv_area"] == 1
    for name in ("Test_Normal.png", "Test_ID.png"):
        shown_with = (tmp_path / "with" / name).read_bytes()
        assert shown_with == (tmp_path / "plain" / name).read_bytes(), name

    write(tmp_path / "low.glb", [point], {"Body": (200, 200, 200)})
    assert "has an area in the UV" in str(bake("only", fails=True, maps=["Normal", "ID"]))


def test_a_longer_ray_counts_only_on_what_the_part_may_show(bake: Bake, tmp_path: Path) -> None:
    given = {"parts": "parts.json", "legend": "legend.json"}
    report = bake("own", **given)
    assert shown(tmp_path / "own") == [SKIN, SKIN, NONE, CLOTH]
    parts = report["parts"]
    assert [parts[p]["hit"] for p in "abcd"] == [1.0, 1.0, 0.0, 1.0]
    assert [parts[p]["by_a_longer_ray"] for p in "abcd"] == [0, TEXELS, 0, 0]
    assert parts["d"]["of_another_region"] == 1.0
    assert report["of_its_own_region"] == pytest.approx(2 / 3, abs=1e-5)

    report = bake("kin", **given, kin={"Skin": ["Bone"]})
    assert shown(tmp_path / "kin") == [SKIN, SKIN, BONE, CLOTH]
    assert report["parts"]["c"] == {
        "texels": TEXELS,
        "hit": 1.0,
        "by_a_longer_ray": TEXELS,
        "of_another_region": 0.0,
    }


def test_a_loose_sheet_in_front_is_no_hit_of_the_part_behind(bake: Bake, tmp_path: Path) -> None:
    """The second ray starts under the cloth and meets the skin; one from over it meets the cloth
    again, which a part of skin may not show."""
    given = {"parts": "parts.json", "legend": "legend.json", "loose": "Cloth"}
    report = bake("under", **given, rays_cm=[1, [0.2, 3]])
    assert shown(tmp_path / "under") == [SKIN, SKIN, NONE, SKIN]
    assert report["loose_sheet_in_front"] == TEXELS and report["parts"]["d"]["hit"] == 1.0
    report = bake("over", **given)
    assert shown(tmp_path / "over") == [SKIN, SKIN, NONE, NONE]
    assert report["parts"]["d"]["hit"] == 0.0


def test_a_longer_ray_that_shows_the_own_region_goes_first(bake: Bake, tmp_path: Path) -> None:
    given = {"parts": "parts.json", "legend": "legend.json", "own_first": True}
    report = bake("own", **given, rays_cm=[1, [0.2, 3]])
    assert shown(tmp_path / "own") == [SKIN, SKIN, NONE, SKIN]
    assert report["parts"]["d"]["by_a_longer_ray"] == TEXELS
    report = bake("none_shows_it", **given)
    assert shown(tmp_path / "none_shows_it") == [SKIN, SKIN, NONE, CLOTH]
    assert report["parts"]["d"]["of_another_region"] == 1.0


@pytest.mark.skipif(os.environ.get("UZP_NO_GPU") == "1", reason="casts rays on the graphics card")
def test_the_card_chooses_the_rays_the_processor_chooses(bake: Bake, tmp_path: Path) -> None:
    given = {"parts": "parts.json", "legend": "legend.json", "loose": "Cloth"}
    reports = {
        backend: bake(backend, "--gpu-backend", backend, **given, rays_cm=[1, [0.2, 3]])
        for backend in (CARD, PROCESSOR)
    }
    assert reports[PROCESSOR].pop("cast_by") == "processor" != reports[CARD].pop("cast_by")
    for report in reports.values():
        del report["seconds"]
    assert reports[CARD]["parts"] == reports[PROCESSOR]["parts"]
    assert reports[CARD]["maps"] == reports[PROCESSOR]["maps"]


def test_texels_without_a_hit_take_the_nearest_one(bake: Bake, tmp_path: Path) -> None:
    report = bake("out", parts="parts.json", padding=8)
    image = pixels(tmp_path / "out" / "Test_ID.png")[..., ::-1]
    strip = image[:, 2 * STRIP : 3 * STRIP]
    assert (strip[:, :8] == SKIN).all() and (strip[:, -8:] == CLOTH).all()
    assert (strip[:, 8:-8] == 0).all()
    assert report["without_hit"] == TEXELS and report["without_hit_filled"] == 16 * SIZE


def heights(maps: Path) -> list[int]:
    """The one code of each strip of the Height map, 16 bits and one channel."""
    image = pixels(maps / "Test_Height.png")
    assert image.dtype == np.uint16 and image.ndim == 2
    strips = [np.unique(image[:, s * STRIP : (s + 1) * STRIP]) for s in range(4)]
    assert all(len(codes) == 1 for codes in strips), strips
    return [int(codes[0]) for codes in strips]


def code(centimetres: float, white: float, depth: float) -> int:
    return round(65535 * (centimetres - white + depth) / depth)


def test_height_is_the_way_from_the_low_to_the_high(bake: Bake, tmp_path: Path) -> None:
    """Of the plates -0.5, -2, -2 and 0.5 cm over the strips. Without limits the range is what was
    found, with them it is the limits, and the other maps stay as they are."""
    plain = bake("plain")["maps"]
    report = bake("free", maps=["ID", "AO", "Height"])["maps"]
    assert (report["ID"], report["AO"]) == (plain["ID"], plain["AO"]) and "Height" not in plain
    about = report["Height"]
    assert (about["depth_cm"], about["white_cm"], about["found_cm"]) == (2.5, 0.5, [-2.0, 0.5])
    near = [code(h, 0.5, 2.5) for h in (-0.5, -2, -2, 0.5)]
    assert np.abs(np.subtract(heights(tmp_path / "free"), near)).max() <= 2

    about = bake("held", maps=["Height"], height={"limit_cm": [1, 3]})["maps"]["Height"]
    assert (about["depth_cm"], about["white_cm"], about["beyond_the_limits"]) == (4.0, 1.0, 0.0)
    near = [code(h, 1, 4) for h in (-0.5, -2, -2, 0.5)]
    assert np.abs(np.subtract(heights(tmp_path / "held"), near)).max() <= 2


def test_height_beyond_the_limits_of_its_region_is_that_beside_it(
    bake: Bake, tmp_path: Path
) -> None:
    """Skin goes 1 cm in and not out: the strips at -2 and 0.5 cm met something else. They take the
    height of the strip at -0.5 as far as the padding goes, and beyond it their limit."""
    keys: dict[str, Any] = {
        "maps": ["Height"],
        "parts": "parts.json",
        "kin": {"Skin": ["Bone", "Cloth"]},
        "height": {"limit_cm": 1.5, "regions": {"Skin": [0, 1]}},
    }
    about = bake("far", padding=STRIP, **keys)["maps"]["Height"]
    assert (about["depth_cm"], about["beyond_the_limits"]) == (3.0, 0.75)
    beside, deep, out = (code(h, 1.5, 3) for h in (-0.5, -1, 0))
    assert np.abs(np.subtract(heights(tmp_path / "far"), [beside, beside, deep, out])).max() <= 2
    bake("none", padding=0, **keys)
    assert np.abs(np.subtract(heights(tmp_path / "none"), [beside, deep, deep, out])).max() <= 2


def test_a_texel_without_a_hit_has_the_height_beside_it(bake: Bake, tmp_path: Path) -> None:
    bake("out", maps=["Height"], parts="parts.json", padding=64, height={"limit_cm": 3})
    image = pixels(tmp_path / "out" / "Test_Height.png").astype(int)
    missed = image[SIZE // 2, 2 * STRIP : 3 * STRIP]  # bone, which skin may not show
    near = [code(h, 3, 6) for h in (-2, 0.5)]
    half = STRIP // 2
    assert np.abs(missed[:half] - near[0]).max() <= 2 and np.abs(missed[half:] - near[1]).max() <= 2


def test_the_regions_may_come_from_a_file(bake: Bake, tmp_path: Path) -> None:
    """One label a triangle gives the same maps as the colours of the materials do."""
    given = {"parts": "parts.json", "legend": "legend.json"}
    bake("colours", **given)
    names = list(COLOURS)
    high = [plate(strip, height, 0, 0.6) for _, strip, height in PLATES]
    write(tmp_path / "plain.glb", high, {"Clay": (255, 255, 255)})
    labels = np.repeat([names.index(material) for material, _, _ in PLATES], 2)
    np.save(tmp_path / "labels.npy", labels.astype(np.int32))
    bake("labels", **given, high="plain.glb", labels="labels.npy")
    for name in ("Test_ID.png", "Test_AO.png"):
        files = [(tmp_path / out / name).read_bytes() for out in ("colours", "labels")]
        assert files[0] == files[1], name

    np.save(tmp_path / "labels.npy", labels[:-1].astype(np.int32))
    said = bake("none", **given, high="plain.glb", labels="labels.npy", fails=True)["said"]
    assert "there are 9 and the high mesh has 10 triangles" in said
    said = bake("none", **given, high="plain.glb", fails=True)["said"]
    assert "255, 255, 255, which the legend does not have" in said


def test_a_wrong_plan_is_told_whole_and_bakes_nothing(bake: Bake) -> None:
    said = bake("none", rays_cm=[0], high="gone.glb", maps=["Colour"], rough=1, fails=True)["said"]
    for part in ("rays_cm", "gone.glb", "there is no map Colour", "rough"):
        assert part in said, said
    given = {"parts": "parts.json", "legend": "legend.json"}
    said = bake("none", **given, kin={"Skin": ["Horn"]}, loose="Rag", fails=True)["said"]
    assert "no region is called Horn" in said and "no region is called Rag" in said
    assert "need the parts" in bake("none", loose="Cloth", fails=True)["said"]
    assert "power of two" in bake("none", "--size", "300", fails=True)["said"]
    assert "'maps' does not list" in bake("none", height={"limit_cm": 1}, fails=True)["said"]
    wrong = {"limit_cm": -1, "regions": {"Skin": "deep"}}
    said = bake("none", maps=["Height"], height=wrong, fails=True)["said"]
    assert "height.limit_cm" in said and "height.regions.Skin" in said and "needs the parts" in said
    horn = {"limit_cm": 1, "regions": {"Horn": 0}}
    said = bake("none", maps=["Height"], **given, height=horn, fails=True)["said"]
    assert "no region is called Horn" in said


MAPS = {
    "normal_base": ("Normal", "RGB"),
    "ambient_occlusion": ("AO", "L"),
    "id": ("ID", "RGB"),
    "world_space_normals": ("WorldSpaceNormal", "RGB"),
    "position": ("Position", "RGB"),
    "curvature": ("Curvature", "L"),
    "thickness": ("Thickness", "L"),
}
PROJECT = """
production(mesh=WORK + "/low.fbx")
t = ts.all_texture_sets()[0]
p = centimetres(t)
c, a = p.common(), p.baker(M.AO)
p.set({c["IgnoreBackface"]: True, c["SmoothNormals"]: True, c["DilationWidth"]: 0,
       a["MinDistance"]: 1e-4, a["NbSecondary"]: 64})
report = bake(t)
assert report["status"] == "Success", report
for n, letters in NAMES.items():
    channels = [{"destChannel": c, "srcChannel": c, "srcMapType": "meshMap", "srcMapName": n}
                for c in letters]
    parameters = {"fileFormat": "png", "bitDepth": "8" if n == "id" else "16", "sizeLog2": 8,
                  "paddingAlgorithm": "passthrough", "dithering": False}
    files = export.export_project_textures({
        "exportShaderParams": False, "exportPath": WORK + "/project/" + n,
        "defaultExportPreset": "p",
        "exportPresets": [{"name": "p", "maps": [{"fileName": n, "channels": channels}]}],
        "exportList": [{"rootPath": t.name()}], "exportParameters": [{"parameters": parameters}]})
    assert files.status == export.ExportStatus.Success, files.message
"""


def test_the_maps_are_those_of_a_bake_in_a_project(painter: Path, tmp_path: Path) -> None:  # noqa: F811
    """One distance, on the processor: a texel with a hit has the value a project's bake gives."""
    creature(tmp_path, 0.01)
    names = {name: letters for name, (_, letters) in MAPS.items()}
    script = tmp_path / "project.py"
    script.write_text(FACADE_PRELUDE + BAKE + f"\nNAMES = {names!r}\n" + PROJECT, encoding="utf-8")
    plan = {
        "schema": "uzpainter/bake/1",
        "name": "Test",
        "mesh": "low.fbx",
        "high": "high.fbx",
        "rays_cm": [[0.3, 0.8]],
        "size": 256,
        "ao": {"distance_cm": 8, "rays": 64},
        "curvature": {"radius_cm": 0.5, "rays": 8},
        "thickness": {"distance_cm": 10, "rays": 16, "spread": 30},
        "padding": 0,
    }
    (tmp_path / "plan.json").write_text(json.dumps(plan), encoding="utf-8")
    ways = (
        ["run", str(script), str(tmp_path)],
        ["bake", str(tmp_path / "plan.json"), "--out", str(tmp_path / "plan")],
    )
    for arguments in ways:
        process = subprocess.run(
            [str(painter), *arguments, "--gpu-backend", "vulkan"],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=300,
            check=False,
        )
        assert process.returncode == 0, process.stdout + process.stderr
    hit = pixels(tmp_path / "plan" / "Test_ID.png").any(axis=2)
    assert 0.5 < hit.mean() < 1.0
    for name, (usage, _) in MAPS.items():
        plan_map = pixels(tmp_path / "plan" / f"Test_{usage}.png")
        project_map = pixels(tmp_path / "project" / name / f"{name}.png")
        assert plan_map.dtype == project_map.dtype, usage
        assert (plan_map[hit] == project_map[hit]).all(), usage
