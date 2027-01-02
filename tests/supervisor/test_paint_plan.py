"""`UzPainter.exe paint` (`src/python/PAINT.md`; task phase6_paint-plan): a project made from one
JSON file, repainted by the names of its regions, and its maps exported.

CPU only. The expected texels are the values the plan states."""

from __future__ import annotations

import json
import shutil
import subprocess
from pathlib import Path
from typing import Any

import cv2
import numpy as np
import numpy.typing as npt
import pytest

from tests.python.conftest import PLANE

RED, BLUE = "#FF0000", "#0000FF"
Json = dict[str, Any]


def image(path: Path, values: npt.NDArray[np.uint8]) -> None:
    path.parent.mkdir(exist_ok=True)
    assert cv2.imwrite(str(path), values[..., ::-1] if values.ndim == 3 else values)


@pytest.fixture
def plan(tmp_path: Path) -> Json:
    """A plane, red on the left and blue on the right of its ID map, and the plan that paints it."""
    ids = np.zeros((256, 256, 3), np.uint8)
    ids[:, :128, 0] = ids[:, 128:, 2] = 255
    image(tmp_path / "baked" / "id.png", ids)
    image(tmp_path / "baked" / "ao.png", np.full((256, 256), 200, np.uint8))
    flat = np.zeros((16, 16, 3), np.uint8)
    flat[:] = (120, 60, 40)
    image(tmp_path / "swatches" / "flesh_tile.png", flat)
    image(tmp_path / "swatches" / "flesh_rough.png", np.full((16, 16), 102, np.uint8))
    image(tmp_path / "swatches" / "flesh_height.png", np.full((16, 16), 128, np.uint8))
    upper = np.zeros((256, 256), np.uint8)
    upper[:128] = 255
    image(tmp_path / "masks" / "M_upper.png", upper)
    shutil.copy(PLANE, tmp_path / "plane.obj")
    return {
        "schema": "uzpainter/paint/1",
        "name": "Plane",
        "mesh": "plane.obj",
        "size": 256,
        "mesh_maps": {"ID": "baked/id.png", "AO": "baked/ao.png"},
        "swatches": "swatches",
        "masks": "masks",
        "ids": {"red": RED},
        "base": {"color": [62, 46, 44]},
        "regions": [
            {
                "name": "Skin",
                "id": "red",
                "layers": [
                    {"type": "swatch", "label": "Flesh", "swatch": "flesh", "tile_cm": 50},
                    {
                        "type": "fill",
                        "label": "Blood",
                        "color": [16, 200, 50],
                        "rough": 0.2,
                        "mask": {"type": "map", "name": "M_upper.png"},
                    },
                ],
            },
            {
                "name": "Horn",
                "id": BLUE,
                "layers": [{"type": "fill", "label": "Bone", "color": "#9E886A", "rough": 0.6}],
            },
        ],
        "glow": [{"name": "Ember", "emissive": "#FF6010", "mask": "M_upper.png"}],
    }


def paint(
    painter: Path, tmp_path: Path, plan: Json, *options: str
) -> subprocess.CompletedProcess[str]:
    file = tmp_path / "plan.json"
    file.write_text(json.dumps(plan), encoding="utf-8")
    command = [str(painter), "paint", str(file), "--out", str(tmp_path / "plane.uzp"), *options]
    return subprocess.run(command, capture_output=True, text=True, timeout=300, check=False)


def painted(painter: Path, tmp_path: Path, plan: Json, *options: str) -> Json:
    run = paint(painter, tmp_path, plan, *options)
    assert run.returncode == 0, run.stderr
    report: Json = json.loads(run.stdout)
    return report


def corners(folder: Path, name: str) -> list[list[int]]:
    """The RGB codes in the middle of the upper left, upper right, lower left and lower right."""
    [file] = folder.glob(f"*_{name}.png")
    shown = cv2.imread(str(file), cv2.IMREAD_COLOR)
    assert shown is not None
    quarter, side = shown.shape[0] // 4, shown.shape[0]
    places = [(y, x) for y in (quarter, side - quarter) for x in (quarter, side - quarter)]
    return [shown[y, x, ::-1].tolist() for y, x in places]


def near(shown: list[list[int]], expected: list[tuple[int, int, int]]) -> None:
    assert np.abs(np.subtract(shown, expected)).max() <= 1, shown


def test_a_plan_makes_the_project_and_repaints_one_region(
    painter: Path, tmp_path: Path, plan: Json
) -> None:
    """1.2 to 1.4: every region where its ID colour is, the maps beside it; `--only` changes the
    named region in its place and leaves the others and what the plan does not name."""
    report = painted(painter, tmp_path, plan, "--maps", str(tmp_path / "maps"))
    assert report["created"] is True and report["kept"] == []
    assert report["painted"] == ["Skin", "Horn", "Ember"] and report["layers"] == 5
    flesh, blood, bone = (120, 60, 40), (16, 200, 50), (0x9E, 0x88, 0x6A)
    ember, dark = (0xFF, 0x60, 0x10), (0, 0, 0)
    maps = tmp_path / "maps"
    near(corners(maps, "BaseColor"), [blood, bone, flesh, bone])
    near(corners(maps, "ORM"), [(200, 51, 0), (200, 153, 0), (200, 102, 0), (200, 153, 0)])
    near(corners(maps, "Emissive"), [ember, ember, dark, dark])
    near(corners(maps, "AO"), [(200, 200, 200)] * 4)
    near(corners(maps, "Normal"), [(128, 128, 255)] * 4)

    skin, horn = plan["regions"]
    skin["layers"][1]["color"] = "#203040"
    horn["layers"][0] = {"type": "swatch", "label": "Later", "swatch": "not made yet", "tile_cm": 1}
    look = ("--maps", str(tmp_path / "look"), "--size", "128")
    report = painted(painter, tmp_path, plan, "--only", "Skin", *look)
    assert report["created"] is False and report["painted"] == ["Skin"]
    assert report["maps"]["size"] == 128
    near(corners(tmp_path / "look", "BaseColor"), [(0x20, 0x30, 0x40), bone, flesh, bone])
    near(corners(tmp_path / "look", "Emissive"), [ember, ember, dark, dark])

    del plan["regions"][1], plan["glow"][0]
    report = painted(painter, tmp_path, plan)
    assert sorted(report["kept"]) == ["Ember", "Horn"] and "maps" not in report


def islands(tmp_path: Path, plan: Json) -> None:
    """The plan on two UV islands. Of the texels between them the ID map gives all to the right one,
    and the export fills the nearer half with the left one."""
    lines = ["o Plane"]
    for left in (0.1, 0.6):
        corners_uv = ((left, 0.1), (left + 0.3, 0.1), (left + 0.3, 0.9), (left, 0.9))
        lines += [f"v {20 * u - 10} 0 {10 - 20 * v}" for u, v in corners_uv]
        lines += [f"vt {u} {v}" for u, v in corners_uv]
    lines += ["vn 0 1 0", "usemtl Plane"]
    lines += [
        f"f {a}/{a}/1 {a + b}/{a + b}/1 {a + c}/{a + c}/1"
        for a in (1, 5)
        for b, c in ((1, 2), (2, 3))
    ]
    (tmp_path / "plane.obj").write_text("\n".join(lines) + "\n", encoding="utf-8")
    ids = np.zeros((256, 256, 3), np.uint8)
    ids[:, :103, 0] = ids[:, 103:, 2] = 255
    image(tmp_path / "baked" / "id.png", ids)
    plan["glow"] = []


def test_a_repaint_says_where_the_maps_changed(painter: Path, tmp_path: Path, plan: Json) -> None:
    """phase6_repaint-stays-local 1.3 to 1.5: the other region keeps its bytes, and the texels
    between the islands, which hold the repainted one's colour, are not counted as its own."""
    islands(tmp_path, plan)
    maps = tmp_path / "maps"
    look = ("--maps", str(maps), "--size", "128")
    assert "changed" not in painted(painter, tmp_path, plan, "--maps", str(maps))
    first = {file.name: cv2.imread(str(file)) for file in maps.glob("*.png")}
    assert "changed" not in painted(painter, tmp_path, plan, *look)  # no maps of this size yet

    plan["regions"][0]["layers"][1]["color"] = "#203040"
    report = painted(painter, tmp_path, plan, "--only", "Skin", "--maps", str(maps))
    [base] = (name for name in first if name.endswith("_BaseColor.png"))
    assert sorted(report["changed"]) == sorted(first)
    before, after = first[base], cv2.imread(str(maps / base))
    assert before is not None and after is not None
    apart = np.abs(before.astype(int) - after.astype(int)).max(axis=2)
    assert (apart[:, 154:230] == 0).all() and (apart[:, 104:127] > 2).any()
    changed = report["changed"][base]
    assert changed["changed"] == pytest.approx((apart > 0).mean(), abs=1e-6)
    [skin] = changed["regions"]
    island = apart[26:230, 26:102]
    assert skin["name"] == "Skin"
    assert skin["changed"] == skin["over_2"] == pytest.approx((island > 2).mean(), abs=0.02)
    assert changed["elsewhere"]["over_2"] > 0
    assert all(
        not each["regions"] for name, each in report["changed"].items() if name.endswith("_AO.png")
    )

    # The numbers of a region are those of its islands, too.
    names = tmp_path / "names.json"
    names.write_text(json.dumps({"Skin": RED, "Horn": BLUE}), encoding="utf-8")
    command = [
        str(painter),
        "review",
        str(tmp_path / "plane.uzp"),
        "--out",
        str(tmp_path / "review"),
    ]
    command += ["--maps", str(maps), "--names", str(names)]
    run = subprocess.run(command, capture_output=True, text=True, timeout=300, check=False)
    assert run.returncode == 0, run.stderr
    [horn] = (each for each in json.loads(run.stdout)["regions"] if each["name"] == "Horn")
    assert horn["roughness"] == {"p10": 0.6, "p50": 0.6, "p90": 0.6}
    assert len(set(horn["value"].values())) == 1


# A project as Assets3D's `uz_paint.py` makes it: its emission channel is EmissionColor.
OWN_PROJECT = """
import sys
from uzpainter_native import project, textureset as ts
folder = sys.argv[1]
project.create(folder + "/plane.obj", project.Settings(
    normal_map_format=project.NormalMapFormat.OpenGL, default_texture_resolution=256))
stack = ts.get_active_stack()
kinds = {str(channel).split(".")[-1] for channel in stack.all_channels()}
if "Emissive" in kinds:
    stack.remove_channel(ts.ChannelType.Emissive)
if "EmissionColor" not in kinds:
    stack.add_channel(ts.ChannelType.EmissionColor, ts.ChannelFormat.sRGB8)
project.save_as(folder + "/plane.uzp")
result = sorted(str(channel).split(".")[-1] for channel in stack.all_channels())
"""


def skin(folder: Path, name: str) -> npt.NDArray[np.uint8]:
    """The RGB codes of a map well inside the red region, where the plan's mask is black."""
    [file] = folder.glob(f"*_{name}.png")
    shown = cv2.imread(str(file), cv2.IMREAD_COLOR)
    assert shown is not None
    side = shown.shape[0]
    inside = shown[side // 2 + 8 : side - 8, 8 : side // 2 - 8, ::-1]
    out: npt.NDArray[np.uint8] = inside.reshape(-1, 3).astype(np.uint8)
    return out


def test_a_material_takes_another_tone_and_keeps_its_detail(
    painter: Path, tmp_path: Path, plan: Json
) -> None:
    """One tone by the material's own `tone` and by a flat fill: only the first keeps it."""
    noise = np.random.default_rng(7).normal(0, 1, (32, 32, 1))
    tile = np.clip(np.array([120, 80, 70]) * (1 + 0.12 * noise), 0, 255).astype(np.uint8)
    image(tmp_path / "swatches" / "hide_tile.png", tile)
    rough = np.clip(140 + 12 * noise[..., 0], 0, 255).astype(np.uint8)
    image(tmp_path / "swatches" / "hide_rough.png", rough)
    image(tmp_path / "swatches" / "hide_height.png", np.full((32, 32), 128, np.uint8))
    tone, wet = (140, 114, 109), 0.4
    plan["extent_cm"] = 100  # a tile is 32 texels wide, so the region shows several whole ones
    swatch = {"type": "swatch", "label": "Hide", "swatch": "hide", "tile_cm": 12.5}
    flat = {"type": "fill", "label": "Tone", "color": list(tone), "rough": wet, "op": 0.9}
    ways: dict[str, list[Json]] = {
        "plain": [swatch],
        "toned": [{**swatch, "tone": list(tone), "rough": wet}],
        "doubled": [{**swatch, "tone": list(tone), "rough": wet, "detail": 2}],
        "covered": [swatch, flat],
    }
    colour, damp = {}, {}
    for way, layers in ways.items():
        folder = tmp_path / way
        (tmp_path / "plane.uzp").unlink(missing_ok=True)
        plan["regions"][0]["layers"] = layers
        report = painted(painter, tmp_path, plan, "--maps", str(folder))
        left = 0.1 if way == "covered" else 1.0
        assert report["material_left"] == {"Skin": {"BaseColor": left, "Roughness": left}}
        colour[way] = linear(skin(folder, "BaseColor").astype(np.int64))
        damp[way] = skin(folder, "ORM")[:, 1] / 255.0

    def contrast(way: str) -> npt.NDArray[np.float64]:
        return np.asarray(colour[way].std(0) / colour[way].mean(0))

    for way in ("toned", "doubled"):
        assert np.allclose(colour[way].mean(0), linear(np.array(tone)), rtol=0.03), way
        assert abs(damp[way].mean() - wet) < 0.01, way
    assert np.allclose(contrast("toned"), contrast("plain"), rtol=0.05)
    assert abs(damp["toned"].std() / damp["plain"].std() - 1) < 0.05
    assert (contrast("doubled") > 1.7 * contrast("plain")).all()
    assert abs(damp["doubled"].std() / damp["plain"].std() - 2) < 0.1
    assert (contrast("covered") < 0.25 * contrast("plain")).all()
    assert damp["covered"].std() < 0.15 * damp["plain"].std()


def test_a_tone_that_cannot_be_used_is_said(painter: Path, tmp_path: Path, plan: Json) -> None:
    swatch = {"type": "swatch", "swatch": "flesh", "tile_cm": 50}
    plan["regions"][0]["layers"] = [
        {**swatch, "label": "A", "tone": "#8C726D", "base_darken": [1, 2, 3]},
        {**swatch, "label": "B", "tone": "#8C726D", "rough": 0.4, "channels": ["Height"]},
        {**swatch, "label": "C", "detail": 2, "channels": ["Height"]},
    ]
    run = paint(painter, tmp_path, plan)
    assert run.returncode != 0
    for problem in (
        "'base_darken' paints over the tile image",
        "it has a 'tone' and does not write BaseColor",
        "it has a 'rough' and does not write Roughness",
        "'detail' is of the colour and the roughness",
    ):
        assert problem in run.stderr, run.stderr
    assert not (tmp_path / "plane.uzp").exists()


def test_a_project_of_the_python_api_is_painted_and_seen(
    painter: Path, tmp_path: Path, plan: Json
) -> None:
    """MIGRATIONS.md M16: a plan paints a project it did not make, its glow in EmissionColor."""
    script = tmp_path / "make.py"
    script.write_text(OWN_PROJECT, encoding="utf-8")
    command = [str(painter), "run", str(script), str(tmp_path)]
    command += ["--evaluator-profile", "uzp-production-1"]
    made = subprocess.run(command, capture_output=True, text=True, timeout=300, check=False)
    assert made.returncode == 0 and '"EmissionColor"' in made.stdout, made.stdout + made.stderr
    assert '"Emissive"' not in made.stdout
    report = painted(painter, tmp_path, plan, "--maps", str(tmp_path / "maps"))
    assert report["created"] is False and report["painted"] == ["Skin", "Horn", "Ember"]
    ember, dark = (0xFF, 0x60, 0x10), (0, 0, 0)
    near(corners(tmp_path / "maps", "Emissive"), [ember, ember, dark, dark])


def test_a_wrong_plan_makes_nothing_and_says_all_of_it(
    painter: Path, tmp_path: Path, plan: Json
) -> None:
    """1.1: every wrong key, value, name and file in one message, before a project exists; a plan
    of another mesh leaves the project it was given as it was."""
    wrong = json.loads(json.dumps(plan))
    wrong["size"] = 1000
    wrong["colour"] = 1
    del wrong["mesh_maps"]["AO"]
    skin, horn = wrong["regions"]
    skin["layers"][0]["swatch"] = "missing"
    skin["layers"][1]["mask"] = {"type": "smart_mask", "name": "No such mask"}
    horn.update(name="Skin", id="green")
    horn["layers"][0] = {"type": "fill", "label": "Bone", "channels": ["Metallic"], "rough": 2}
    wrong["glow"][0]["mask"] = "none.png"
    run = paint(painter, tmp_path, wrong)
    assert run.returncode == 1
    for part in (
        "size: must be a power of two from 128 to 8192",
        "unknown key 'colour'",
        "mesh_maps: 'AO' is missing",
        "missing_tile.png",
        "No such mask",
        "the name 'Skin' is taken",
        "'ids' has no colour named 'green'",
        "it lists a channel it gives no value for",
        "'rough': must be a number from 0 to 1",
        "none.png",
    ):
        assert part in run.stderr, (part, run.stderr)
    project = tmp_path / "plane.uzp"
    assert not project.exists()
    assert "no region or glow 'Tail'" in paint(painter, tmp_path, plan, "--only", "Tail").stderr
    usage = paint(painter, tmp_path, plan, "--size", "128")
    assert usage.returncode == 2 and "--size" in usage.stderr and not project.exists()

    painted(painter, tmp_path, plan)
    before = project.read_bytes()
    with (tmp_path / "plane.obj").open("a", encoding="utf-8") as mesh:
        mesh.write("# another export\n")
    run = paint(painter, tmp_path, plan)
    assert run.returncode == 1 and "another mesh" in run.stderr
    assert project.read_bytes() == before


def codes(folder: Path, name: str) -> npt.NDArray[np.int64]:
    """The codes of a map, red first."""
    [file] = folder.glob(f"*_{name}.png")
    read = cv2.imread(str(file), cv2.IMREAD_UNCHANGED)
    assert read is not None and read.dtype == np.uint8
    if read.ndim == 3:
        read = read[..., [2, 1, 0, 3][: read.shape[2]]]
    out: npt.NDArray[np.int64] = read.astype(np.int64)
    return out


def run_on(painter: Path, *arguments: str | Path) -> subprocess.CompletedProcess[str]:
    command = [str(painter), *map(str, arguments)]
    return subprocess.run(command, capture_output=True, text=True, timeout=300, check=False)


def test_a_plan_cuts_hair_cards_by_their_opacity(painter: Path, tmp_path: Path, plan: Json) -> None:
    """phase6_character-paint 1.1: only a plan that names an opacity has the map."""
    painted(painter, tmp_path, plan, "--maps", str(tmp_path / "solid"))
    assert not list((tmp_path / "solid").glob("*_Opacity.png"))
    (tmp_path / "plane.uzp").unlink()

    plan["base"]["opacity"] = 0
    mask = {"type": "map", "name": "M_upper.png"}
    cards = {"type": "fill", "label": "Cards", "opacity": 1, "channels": ["Opacity"], "mask": mask}
    plan["regions"][0]["layers"].append(cards)
    painted(painter, tmp_path, plan, "--maps", str(tmp_path / "maps"))
    near(corners(tmp_path / "maps", "Opacity"), [(255,) * 3, (0,) * 3, (0,) * 3, (0,) * 3])
    for name in ("BaseColor", "ORM"):
        assert (codes(tmp_path / "maps", name) == codes(tmp_path / "solid", name)).all()

    (tmp_path / "plane.uzp").unlink()
    del plan["base"]["opacity"]
    cards.update(opacity=0.4)
    painted(painter, tmp_path, plan, "--maps", str(tmp_path / "torn"))
    near(corners(tmp_path / "torn", "Opacity"), [(102,) * 3, (255,) * 3, (255,) * 3, (255,) * 3])


def test_the_soft_edge_of_a_card_lies_in_the_region_beside_it(
    painter: Path, tmp_path: Path, plan: Json
) -> None:
    """phase6_character-paint-trial 1.3: the ID map ends hard where the strand ends, and the mask
    does not. The cards are whole only when the region of the ground has the same opacity."""
    soft = np.tile(np.clip((160 - np.arange(256)) * 4, 0, 255).astype(np.uint8), (256, 1))
    image(tmp_path / "masks" / "M_cards.png", soft)
    mask = {"type": "map", "name": "M_cards.png"}
    cards = {"type": "fill", "label": "Cards", "opacity": 1, "mask": mask}
    plan["base"]["opacity"] = 0
    strands, ground = plan["regions"]
    strands["layers"].append(cards)
    painted(painter, tmp_path, plan, "--maps", str(tmp_path / "cut"))
    cut = codes(tmp_path / "cut", "Opacity")
    assert np.abs(cut[:, :126] - soft[:, :126]).max() <= 1 and cut[:, 130:].max() == 0

    (tmp_path / "plane.uzp").unlink()
    ground["layers"].append(cards)
    painted(painter, tmp_path, plan, "--maps", str(tmp_path / "whole"))
    assert np.abs(codes(tmp_path / "whole", "Opacity") - soft).max() <= 1


def test_an_image_layer_paints_the_images_it_names(
    painter: Path, tmp_path: Path, plan: Json
) -> None:
    """An `image` layer lays its images in the UV on their channels, under the layer's mask, and
    leaves the channels it does not name."""
    colour = np.zeros((256, 256, 3), np.uint8)
    colour[:] = (30, 90, 160)
    image(tmp_path / "masks" / "T_front.png", colour)
    image(tmp_path / "masks" / "T_front_rough.png", np.full((256, 256), 204, np.uint8))
    front = {
        "type": "image",
        "label": "Front",
        "color": "T_front.png",
        "rough": "T_front_rough.png",
    }
    upper = {"type": "map", "name": "M_upper.png"}
    plan["regions"][1]["layers"].append({**front, "mask": upper})
    painted(painter, tmp_path, plan, "--maps", str(tmp_path / "maps"))
    blood, flesh, bone = (16, 200, 50), (120, 60, 40), (0x9E, 0x88, 0x6A)
    near(corners(tmp_path / "maps", "BaseColor"), [blood, (30, 90, 160), flesh, bone])
    near(
        corners(tmp_path / "maps", "ORM"),
        [(200, 51, 0), (200, 204, 0), (200, 102, 0), (200, 153, 0)],
    )
    plan["regions"][1]["layers"][-1] = {**front, "tile_cm": 5}
    refused = paint(painter, tmp_path, plan)
    assert refused.returncode != 0 and "tile_cm" in refused.stderr


def waves() -> npt.NDArray[np.uint8]:
    x, y = np.meshgrid(np.arange(256), np.arange(256))
    return np.asarray(np.round(127.5 + 90 * np.sin(x / 9) * np.cos(y / 14)), np.uint8)


def test_one_project_gives_the_normal_map_of_both_engines(
    painter: Path, tmp_path: Path, plan: Json
) -> None:
    """1.2: the other maps are the same bytes, and a map is not compared with the other format's."""
    image(tmp_path / "masks" / "H_waves.png", waves())
    relief = {"type": "relief", "label": "Waves", "map": "H_waves.png"}
    plan["regions"][0]["layers"].append(relief)
    maps, other = tmp_path / "maps", tmp_path / "directx"
    painted(painter, tmp_path, plan, "--maps", str(maps))
    opengl, colour = codes(maps, "Normal"), codes(maps, "BaseColor")
    report = painted(painter, tmp_path, plan, "--maps", str(maps), "--normal", "directx")
    assert "changed" not in report
    directx = codes(maps, "Normal")
    assert (opengl[:, :128, 1].std() > 3) and (colour == codes(maps, "BaseColor")).all()
    assert np.abs(opengl[..., 1] + directx[..., 1] - 255).max() <= 1
    assert (opengl[..., [0, 2]] == directx[..., [0, 2]]).all()

    before = (tmp_path / "plane.uzp").read_bytes()
    run = run_on(painter, "maps", tmp_path / "plane.uzp", "--out", other, "--normal", "directx")
    assert run.returncode == 0, run.stderr
    assert json.loads(run.stdout)["maps"]["size"] == 256
    for file in other.glob("*.png"):
        assert file.read_bytes() == (maps / file.name).read_bytes(), file.name
    assert (tmp_path / "plane.uzp").read_bytes() == before
    for wrong in (["--normal", "directx"], ["--maps", str(maps), "--normal", "unreal"]):
        usage = paint(painter, tmp_path, plan, *wrong)
        assert usage.returncode == 2 and "--normal is" in usage.stderr


def linear(values: npt.NDArray[np.int64]) -> npt.NDArray[np.float64]:
    v = values / 255
    return np.where(v <= 0.04045, v / 12.92, ((v + 0.055) / 1.055) ** 2.4)


def test_the_height_is_the_baked_and_the_painted_one(
    painter: Path, tmp_path: Path, plan: Json
) -> None:
    """In centimetres, one over the other: 2 cm baked, 0.5 cm painted. A larger bake gives the mean
    of its texels."""
    baked = np.zeros((512, 512), np.uint16)
    baked[:, 256:] = 65535
    assert cv2.imwrite(str(tmp_path / "baked" / "height.png"), baked)
    image(tmp_path / "masks" / "H_up.png", np.repeat([[255], [128]], 128, 0).repeat(256, 1))
    plan["regions"][1]["layers"].append({"type": "relief", "label": "Up", "map": "H_up.png"})
    maps = ("--maps", str(tmp_path / "maps"))
    assert "height" not in painted(painter, tmp_path, plan, *maps)
    assert not [*(tmp_path / "maps").glob("*Height*")]

    plan["height"] = {"baked": "baked/height.png", "baked_cm": 2, "painted_cm": 0.5}
    about = painted(painter, tmp_path, plan, *maps)["height"]
    assert about["depth_cm"] == 2.5
    file = tmp_path / "maps" / about["file"]
    both = cv2.imread(str(file), cv2.IMREAD_UNCHANGED)
    assert both is not None and both.dtype == np.uint16 and both.shape == (256, 256)
    painted_only = cv2.imread(str(file).replace("_Height", "_PaintedHeight"), cv2.IMREAD_UNCHANGED)
    assert painted_only is not None and painted_only[32, 200] > painted_only[200, 200] + 9000
    whole = (2 * baked[::2, ::2].astype(float) + 0.5 * painted_only) / 2.5
    assert np.abs(both - whole).max() <= 1

    del plan["height"]["painted_cm"]
    about = painted(painter, tmp_path, plan, *maps)["height"]
    both = cv2.imread(str(file), cv2.IMREAD_UNCHANGED)
    assert about["depth_cm"] == 2 and both is not None and (both == baked[::2, ::2]).all()

    plan["height"] = {"baked": "gone.png"}
    said = paint(painter, tmp_path, plan).stderr
    assert "there is no file" in said and "go together" in said


def test_a_layer_apart_lies_over_the_plain_base(painter: Path, tmp_path: Path, plan: Json) -> None:
    """1.3: the base has no scar; the scar's files laid over it by their alpha give the paint with
    the scar in it, and outside its mask they hold its nearest colour."""
    islands(tmp_path, plan)
    soft = np.zeros((256, 256), np.uint8)
    soft[60:200, 40:90] = 255
    image(
        tmp_path / "masks" / "M_scar.png", np.asarray(cv2.GaussianBlur(soft, (0, 0), 8), np.uint8)
    )
    image(tmp_path / "masks" / "H_waves.png", waves())
    mask = {"type": "map", "name": "M_scar.png"}
    tissue = {"type": "fill", "label": "Tissue", "color": "#C04838", "rough": 0.3, "op": 0.8}
    ridge = {"type": "relief", "label": "Ridge", "map": "H_waves.png", "mask": mask}
    scar = {"name": "Scar", "id": "red", "layers": [{**tissue, "mask": mask}, ridge]}
    maps, apart = tmp_path / "maps", tmp_path / "maps" / "apart"
    painted(painter, tmp_path, plan, "--maps", str(tmp_path / "plain"))
    plan["regions"].append({**scar, "apart": True})
    report = painted(painter, tmp_path, plan, "--maps", str(maps))
    names = [f"Plane_Scar_{name}.png" for name in ("BaseColor", "Roughness", "Normal")]
    assert report["apart"] == [{"layer": "Scar", "files": names, "blend": []}]
    assert sorted(file.name for file in apart.iterdir()) == sorted(names)
    for file in (tmp_path / "plain").glob("*.png"):
        assert file.read_bytes() == (maps / file.name).read_bytes(), file.name

    project = tmp_path / "plane.uzp"
    run = run_on(painter, "maps", project, "--out", tmp_path / "again", "--layer", "Scar")
    assert run.returncode == 0, run.stderr
    assert json.loads(run.stdout)["layers"] == report["apart"]
    for name in names:
        assert (tmp_path / "again" / name).read_bytes() == (apart / name).read_bytes(), name
    run = run_on(painter, "maps", project, "--out", tmp_path / "none", "--layer", "Scar,Wart")
    assert run.returncode == 1 and "no root layer 'Wart': there are Scar, Horn, Skin" in run.stderr
    assert not (tmp_path / "none").exists()

    project.unlink()
    plan["regions"][-1] = scar
    painted(painter, tmp_path, plan, "--maps", str(tmp_path / "whole"))
    island = np.zeros((256, 256), bool)
    island[27:229, 27:101] = island[27:229, 155:229] = True
    colour, rough = codes(apart, "BaseColor"), codes(apart, "Roughness")
    alpha = colour[..., 3:] / 255
    assert alpha[130, 65] == pytest.approx(0.8, abs=0.01) and (alpha[:, 128:] == 0).all()
    assert np.abs(colour[island][:, :3] - (0xC0, 0x48, 0x38)).max() <= 1
    laid = linear(codes(maps, "BaseColor")) * (1 - alpha) + linear(colour[..., :3]) * alpha
    whole = linear(codes(tmp_path / "whole", "BaseColor"))
    assert np.abs(laid - whole)[island].max() < 0.006
    laid_rough = codes(maps, "ORM")[..., 1] * (1 - rough[..., 3] / 255)
    laid_rough = laid_rough + rough[..., 0] * rough[..., 3] / 255
    assert np.abs(laid_rough - codes(tmp_path / "whole", "ORM")[..., 1])[island].max() <= 1.5
    # The base is flat here, so the relief alone is the normal of the whole paint.
    relief, normal = codes(apart, "Normal"), codes(tmp_path / "whole", "Normal")
    assert np.abs(relief[..., :3] - normal)[island].max() <= 1
    assert np.abs(relief[..., 1] - 128)[island].max() > 10


def test_a_glow_apart_says_that_it_adds(painter: Path, tmp_path: Path, plan: Json) -> None:
    plan["glow"][0]["apart"] = True
    report = painted(painter, tmp_path, plan, "--maps", str(tmp_path / "maps"))
    [ember] = report["apart"]
    assert ember["files"] == [f"{ember['files'][0].split('_Ember_')[0]}_Ember_Emissive.png"]
    [mixing] = ember["blend"]
    assert (mixing["layer"], mixing["mode"]) == ("Ember", "LinearDodge")
    near(corners(tmp_path / "maps", "Emissive"), [(0, 0, 0)] * 4)
    shown = codes(tmp_path / "maps" / "apart", "Emissive")
    assert (shown[:128, :, 3] == 255).all() and (shown[128:, :, 3] == 0).all()
    assert np.abs(shown[..., :3] - (0xFF, 0x60, 0x10)).max() <= 1


def test_a_body_is_a_small_plan_over_the_common_one(
    painter: Path, tmp_path: Path, plan: Json
) -> None:
    """1.4: another mesh, baked map and colours; the rest, and the files it names, stay common."""
    (tmp_path / "common.json").write_text(json.dumps(plan), encoding="utf-8")
    elf = tmp_path / "bodies" / "elf"
    elf.mkdir(parents=True)
    shutil.copy(PLANE, elf / "elf.obj")
    image(elf / "ao.png", np.full((256, 256), 90, np.uint8))
    small: Json = {
        "schema": "uzpainter/paint/1",
        "over": "../../common.json",
        "name": "Elf",
        "mesh": "elf.obj",
        "mesh_maps": {"AO": "ao.png"},
        "regions": [
            {
                "name": "Skin",
                "layers": [
                    {"label": "Blood", "color": "#304050"},
                    {"type": "fill", "label": "Shine", "rough": 0.1},
                ],
            }
        ],
    }
    file, out = elf / "elf.json", tmp_path / "elf.uzp"

    def paint_elf(*options: str | Path) -> subprocess.CompletedProcess[str]:
        file.write_text(json.dumps(small), encoding="utf-8")
        return run_on(painter, "paint", file, "--out", out, *options)

    run = paint_elf("--maps", tmp_path / "elf")
    assert run.returncode == 0, run.stderr
    assert json.loads(run.stdout)["painted"] == ["Skin", "Horn", "Ember"]
    flesh, bone, cloth = (120, 60, 40), (0x9E, 0x88, 0x6A), (0x30, 0x40, 0x50)
    near(corners(tmp_path / "elf", "BaseColor"), [cloth, bone, flesh, bone])
    # The new layer is the highest of its region; the layer under it keeps its own mask.
    near(corners(tmp_path / "elf", "ORM"), [(90, 26, 0), (90, 153, 0)] * 2)

    out.unlink()
    small["regions"][0]["layers"][0]["label"] = "Bloood"
    run = paint_elf()
    assert run.returncode == 1 and "Skin \"Bloood\": 'type' is missing" in run.stderr
    small["over"] = "elf.json"
    assert "is over another plan itself" in paint_elf().stderr and not out.exists()
