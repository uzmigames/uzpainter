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
from uzpainter import project, textureset as ts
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
