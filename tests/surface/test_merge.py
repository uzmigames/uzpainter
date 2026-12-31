"""`UzPainter.exe merge`, several materials on one sheet (`src/surface/SURFACE.md` §4).

The parts are flat squares whose islands sit on whole texels of both sheets, so what a texel should
take is a texel of the source, or the mean of some, and the comparison is exact. No GPU is involved.
"""

from __future__ import annotations

import hashlib
import json
import subprocess
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path
from typing import Any

import numpy as np
import numpy.typing as npt
import pytest

from tests.mesh.mesh_fixtures import (
    FbxGeometry,
    FbxModel,
    GltfNode,
    Primitive,
    fbx_ascii,
    gltf_document,
    write_glb,
)
from tools.images import png

SHEET = 64
Image = npt.NDArray[np.int64]
Corners = list[tuple[float, float]]
Plan = dict[str, Any]


def box(left: float, top: float, side: float) -> Corners:
    """The corners of a square in texels: top left, bottom left, bottom right, top right."""
    return [
        (left, top),
        (left, top + side),
        (left + side, top + side),
        (left + side, top),
    ]


# Where the two parts of most cases lie on the new sheet.
LEFT, RIGHT = box(4, 4, 24), box(36, 4, 24)
AT_LEFT, AT_RIGHT = np.s_[4:28, 4:28], np.s_[4:28, 36:60]


@dataclass
class Part:
    """A square of 1 cm: `old` in texels of its source, `new` in texels of the sheet."""

    source: str
    old: Corners
    new: Corners
    piece: str = ""
    region: str = "Skin"


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def noise(side: int, channels: int = 3, seed: int = 1, depth: int = 8) -> Image:
    return np.random.default_rng(seed).integers(0, 2**depth, (side, side, channels))


def flat(side: int, *value: int) -> Image:
    return np.full((side, side, len(value)), value, np.int64)


class Case:
    """A plan and its files in `folder`. `plan` may be changed until `run`."""

    def __init__(self, exe: Path, folder: Path) -> None:
        self.exe, self.folder = exe, folder
        self.depth = 8  # of the maps `source` writes
        self.plan: Plan = {
            "schema": "uz/merge-plan/1",
            "name": "Set",
            "sheet": {"size": SHEET, "gutter_texels": 4},
            "tangents": {
                "basis": "mikktspace",
                "normal_green_in": "up",
                "normal_green_out": "up",
            },
            "uv": {"new": "TEXCOORD_0", "old": "TEXCOORD_1"},
            "levels": [],
            "sources": {},
        }

    def file(self, name: str, image: Image, depth: int = 8) -> dict[str, str]:
        png.write(self.folder / name, image, depth)
        return {"file": name, "sha256": digest(self.folder / name)}

    def source(self, name: str, size: int, **maps: Image) -> dict[str, Any]:
        files = {
            role: self.file(f"{name}_{role}.png", image, self.depth) for role, image in maps.items()
        }
        source: dict[str, Any] = {"size": [size, size], "address": "clamp", "maps": files}
        if "ORM" in maps:
            source["orm"] = {"r": "occlusion", "g": "roughness", "b": "metallic"}
        self.plan["sources"][name] = source
        return source

    def level(self, *parts: Part) -> None:
        """A GLB with the parts beside each other, each of two triangles."""
        primitive = Primitive([], [], [], [], texcoords={1: []})
        assert primitive.normals is not None and primitive.uvs is not None
        for i, part in enumerate(parts):
            width, height = self.plan["sources"][part.source]["size"]
            x = 0.02 * i
            primitive.positions += [
                (x, 0.01, 0.0),
                (x, 0.0, 0.0),
                (x + 0.01, 0.0, 0.0),
                (x + 0.01, 0.01, 0.0),
            ]
            primitive.normals += [(0.0, 0.0, 1.0)] * 4
            sheet = self.plan["sheet"]["size"]
            primitive.uvs += [(u / sheet, v / sheet) for u, v in part.new]
            primitive.texcoords[1] += [(u / width, v / height) for u, v in part.old]
            primitive.indices += [4 * i + k for k in (0, 1, 2, 0, 2, 3)]
        name = f"level{len(self.plan['levels'])}.glb"
        nodes = [GltfNode("Set", mesh=0)]
        write_glb(self.folder / name, *gltf_document([[primitive]], nodes, ["Set"], [0]))
        self.add_level(name, *parts)

    def add_level(self, name: str, *parts: Part) -> None:
        ranges = [
            {
                "first": 2 * i,
                "count": 2,
                "source": part.source,
                "piece": part.piece or part.source.title(),
                "region": part.region,
            }
            for i, part in enumerate(parts)
        ]
        mesh = {"mesh": name, "sha256": digest(self.folder / name), "ranges": ranges}
        self.plan["levels"].append(mesh)

    def start(self, *more: str, out: str = "out") -> subprocess.CompletedProcess[str]:
        path = self.folder / "plan.json"
        path.write_text(json.dumps(self.plan), encoding="utf-8")
        return subprocess.run(
            [str(self.exe), "merge", str(path), "--out", str(self.folder / out), *more],
            capture_output=True,
            text=True,
            encoding="utf-8",
            timeout=120,
            check=False,
        )

    def run(self, *more: str, out: str = "out") -> dict[str, Any]:
        done = self.start(*more, out=out)
        assert done.returncode == 0, done.stdout + done.stderr
        report: dict[str, Any] = json.loads(done.stdout)
        folder = self.folder / out / report.get("variant", "")
        assert report == json.loads((folder / "merge-report.json").read_text(encoding="utf-8"))
        listed = [entry for each in report["sets"].values() for entry in each["maps"]]
        assert {path.name for path in folder.glob("*.png")} == {entry["file"] for entry in listed}
        for entry in listed:
            assert digest(folder / entry["file"]) == entry["sha256"]
        return report

    def refused(self, *more: str) -> str:
        """The reason, given as one JSON line; nothing is written."""
        done = self.start(*more)
        assert done.returncode == 1, done.stdout + done.stderr
        assert done.stdout == ""
        assert not (self.folder / "out").exists()
        error = json.loads(done.stderr)
        assert list(error) == ["error"]
        return str(error["error"])

    def image(self, role: str, folder: str = "out") -> Image:
        return np.asarray(png.read(self.folder / folder / f"Set_{role}.png"), np.int64)


@pytest.fixture
def case(surface_exe: Path, tmp_path: Path) -> Case:
    return Case(surface_exe, tmp_path)


def two_parts(case: Case, **maps: Image) -> None:
    """Part `a` with `maps`, whole texels of the same size, and part `b` with a grey one."""
    case.source("a", 32, **maps)
    case.source("b", 32, **{role: flat(32, 128, 128, 255) for role in maps})
    case.level(Part("a", box(0, 0, 24), LEFT), Part("b", box(0, 0, 24), RIGHT))


# ── Paint ────────────────────────────────────────────────────────────────────────────────────────


def test_each_part_takes_the_paint_of_its_own_source(case: Case) -> None:
    a, b = noise(32, seed=1), noise(64, seed=2)
    case.source("a", 32, ORM=a)
    case.source("b", 64, ORM=b)
    case.level(Part("a", box(8, 0, 24), LEFT), Part("b", box(16, 16, 48), RIGHT))
    report = case.run()
    got = case.image("ORM")
    np.testing.assert_array_equal(got[AT_LEFT], a[0:24, 8:32])
    # Two texels of `b` on one of the sheet: the mean of the four.
    mean = b[16:64, 16:64].reshape(24, 2, 24, 2, 3).mean((1, 3))
    assert np.abs(got[AT_RIGHT] - mean).max() <= 0.5 + 1e-6
    # The edge goes on over the gutter, and nothing is beyond it.
    np.testing.assert_array_equal(got[4:28, 0:4], got[4:28, 4:5].repeat(4, 1))
    assert (got[40:] == 0).all()

    assert [part["texels_per_cm"] for part in report["parts"]] == [
        {"before": 24, "near": 24},
        {"before": 48, "near": 24},
    ]
    assert report["lost_detail"] == [{"piece": "B", "source": "b", "keeps": 0.5}]
    near = report["sets"]["near"]
    assert near["texels"]["covered"] == 2 * 24 * 24
    assert sum(near["texels"].values()) == SHEET * SHEET
    assert near["overlapping_texels"] == near["unpainted_triangles"] == 0
    assert report["materials"] == {"before": 2, "after": 1}


def test_a_colour_is_averaged_as_light(case: Case) -> None:
    lines = np.zeros((32, 32, 3), np.int64)
    lines[:, ::2] = 255
    case.source("a", 32, BaseColor=lines)
    case.level(Part("a", box(0, 0, 32), box(4, 4, 16)))
    case.run()
    assert (case.image("BaseColor")[4:20, 4:20] == 188).all()


@pytest.mark.parametrize(
    ("turn", "paint", "vector"),
    [
        (lambda c: c, lambda i: i, lambda x, y: (x, y)),
        (lambda c: c[1:] + c[:1], np.rot90, lambda x, y: (-y, x)),
        (lambda c: [c[3], c[2], c[1], c[0]], np.fliplr, lambda x, y: (-x, y)),
    ],
    ids=["straight", "turned", "mirrored"],
)
@pytest.mark.parametrize("green", ["up", "down"])
def test_a_turned_island_turns_its_normals(
    case: Case,
    green: str,
    turn: Callable[[Corners], Corners],
    paint: Callable[[Image], Image],
    vector: Callable[[Any, Any], tuple[Any, Any]],
) -> None:
    x, y = np.random.default_rng(3).uniform(-0.6, 0.6, (2, 32, 32))
    codes = np.stack([x, y, np.sqrt(1 - x * x - y * y)], -1) * 127.5 + 127.5
    normal = np.asarray(np.rint(codes), np.int64)
    grey = noise(32)
    case.source("a", 32, Normal=normal, BaseColor=grey)
    case.plan["tangents"]["normal_green_in"] = green
    case.level(Part("a", box(0, 0, 24), turn(LEFT)))
    case.run()
    np.testing.assert_array_equal(case.image("BaseColor")[AT_LEFT], paint(grey[:24, :24]))
    n = paint(normal[:24, :24]) / 127.5 - 1.0
    right, up = vector(n[..., 0], n[..., 1] if green == "up" else -n[..., 1])
    want = np.stack([right, up, n[..., 2]], -1) * 127.5 + 127.5
    got = case.image("Normal")
    assert np.abs(got[AT_LEFT] - want).max() <= 1.01
    assert (got[40:] == (128, 128, 255)).all()


def test_the_green_of_the_result_may_point_down(case: Case) -> None:
    case.source("a", 32, Normal=flat(32, 128, 200, 230))
    case.plan["tangents"]["normal_green_out"] = "down"
    case.level(Part("a", box(0, 0, 24), LEFT))
    case.run()
    assert np.abs(case.image("Normal")[AT_LEFT] - (128, 55, 230)).max() <= 1


def test_a_missing_map_is_neutral_and_factors_are_multiplied(case: Case) -> None:
    a = case.source("a", 32, BaseColor=flat(32, 200, 200, 200), Normal=flat(32, 128, 128, 255))
    a["factors"] = {"base_color": [1, 0.5, 0], "roughness": 0.4, "metallic": 1}
    b = case.source("b", 32, ORM=flat(32, 10, 100, 200), Emissive=flat(32, 90, 90, 90))
    b["factors"] = {"base_color": [0, 1, 1], "roughness": 0.5}
    case.level(Part("a", box(0, 0, 24), LEFT), Part("b", box(0, 0, 24), RIGHT))
    case.run()
    base = case.image("BaseColor")
    half = 1.055 * (((200 / 255 + 0.055) / 1.055) ** 2.4 / 2) ** (1 / 2.4) - 0.055
    assert (base[AT_LEFT] == (200, round(half * 255), 0)).all()
    assert (base[AT_RIGHT] == (0, 255, 255)).all()
    orm = case.image("ORM")
    assert (orm[AT_LEFT] == (255, 102, 255)).all()
    assert (orm[AT_RIGHT] == (10, 50, 200)).all()
    assert (case.image("Normal")[AT_RIGHT] == (128, 128, 255)).all()
    assert (case.image("Emissive")[AT_LEFT] == 0).all()
    assert (case.image("Emissive")[AT_RIGHT] == 90).all()


def test_the_channels_of_an_orm_map_are_put_in_order(case: Case) -> None:
    packed = noise(32, 4)
    source = case.source("a", 32, ORM=packed)
    source["orm"] = {"r": "metallic", "g": None, "b": "roughness", "a": "occlusion"}
    case.level(Part("a", box(0, 0, 24), LEFT))
    case.run()
    np.testing.assert_array_equal(case.image("ORM")[AT_LEFT], packed[:24, :24][..., [3, 2, 0]])


def test_a_repeating_texture_is_written_out_only_when_asked(case: Case) -> None:
    tile = noise(16)
    source = case.source("a", 16, ORM=tile)
    source["address"] = "repeat"
    case.level(Part("a", box(-8, 8, 32), box(4, 4, 32)))
    assert "repeats" in case.refused()
    source["bake_repeat"] = True
    assert case.run()["repeats_baked"] == ["a"]
    rolled = np.roll(np.tile(tile, (2, 2, 1)), (-8, 8), (0, 1))
    np.testing.assert_array_equal(case.image("ORM")[4:36, 4:36], rolled)


def test_sixteen_bits_reach_the_parts_painted_before(case: Case) -> None:
    # Sheets said to be of 16384 are read one source at a time.
    case.source("a", 16384, BaseColor=flat(32, 100, 100, 100))
    case.depth = 16
    case.source("b", 16384, BaseColor=flat(32, 30000, 30000, 30000))
    case.level(Part("a", box(0, 0, 8192), LEFT), Part("b", box(0, 0, 8192), RIGHT))
    report = case.run()
    assert report["sets"]["near"]["maps"][0]["bits"] == 16
    got = case.image("BaseColor")
    assert (got[AT_LEFT] == 100 * 257).all()
    assert (got[AT_RIGHT] == 30000).all()


def test_the_far_set_is_the_same_layout_made_smaller(case: Case) -> None:
    case.plan["sheet"] = {"size": 64, "far_size": 32, "far_from_level": 1, "gutter_texels": 8}
    orm = noise(32)
    case.source("a", 32, ORM=orm)
    for _ in range(2):
        case.level(Part("a", box(0, 0, 24), LEFT))
    report = case.run()
    near, far = report["sets"]["near"], report["sets"]["far"]
    assert (near["size"], near["gutter_texels"], near["levels"]) == (64, 8, [0])
    assert (far["size"], far["gutter_texels"], far["levels"]) == (32, 4, [1])
    np.testing.assert_array_equal(case.image("ORM")[AT_LEFT], orm[:24, :24])
    mean = orm[:24, :24].reshape(12, 2, 12, 2, 3).mean((1, 3))
    assert np.abs(case.image("Far_ORM")[2:14, 2:14] - mean).max() <= 0.5 + 1e-6
    assert report["parts"][0]["texels_per_cm"] == {"before": 24, "near": 24, "far": 12}


def test_a_variant_writes_the_maps_that_differ(case: Case) -> None:
    two_parts(case, BaseColor=noise(32), ORM=noise(32))
    raven = noise(32, seed=9)
    maps = {"a": {"BaseColor": case.file("raven.png", raven)}}
    case.plan["variants"] = [{"name": "Raven", "maps": maps}]
    assert "no variant 'Bay'" in case.refused("--variant", "Bay")
    report = case.run("--variant", "Raven")
    assert (report["variant"], report["same_as_base"]) == ("Raven", ["ORM"])
    got = case.image("BaseColor", "out/Raven")
    np.testing.assert_array_equal(got[AT_LEFT], raven[:24, :24])
    assert (got[AT_RIGHT] == (128, 128, 255)).all()


def test_the_dye_mask_has_the_areas_in_their_channels(case: Case) -> None:
    two_parts(case, BaseColor=noise(32))
    a, b = noise(32, 1, 5), noise(32, 3, 6)
    masks = [case.file("a.png", a), case.file("b.png", b)]
    case.plan["dye"] = "mask"
    case.plan["dye_areas"] = [
        {"piece": "A", "id": "coat", "source": "a", "mask": masks[0], "channel": "r"},
        {"piece": "B", "id": "seat", "source": "b", "mask": masks[1], "channel": "g"},
        {"piece": "B", "id": "trim", "source": "b", "mask": masks[1], "channel": "b", "to": "r"},
    ]
    report = case.run()
    assert [area["channel"] for area in report["dye_areas"]] == ["g", "b", "r"]
    got = case.image("DyeMask")
    np.testing.assert_array_equal(got[AT_LEFT][..., 1], a[:24, :24, 0])
    assert (got[AT_LEFT][..., [0, 2, 3]] == 0).all()
    np.testing.assert_array_equal(got[AT_RIGHT][..., [2, 0]], b[:24, :24, 1:])
    case.plan["dye_areas"] = [
        {"piece": "A", "id": f"area{i}", "source": "a", "mask": masks[0], "channel": "r"}
        for i in range(5)
    ]
    done = case.start()
    assert done.returncode == 1
    assert "A/area0, A/area1, A/area2, A/area3, A/area4" in json.loads(done.stderr)["error"]


def test_an_fbx_calls_its_layers_by_name(case: Case) -> None:
    orm = noise(32)
    case.source("a", 32, ORM=orm)
    corners = [0, 1, 2, 0, 2, 3]
    layers = [
        [(c[k][0] / side, 1.0 - c[k][1] / side) for k in corners]
        for c, side in ((box(0, 0, 24), 32), (LEFT, SHEET))
    ]
    geometry = FbxGeometry(
        1,
        "Set",
        [(0.0, 1.0, 0.0), (0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (1.0, 1.0, 0.0)],
        [[0, 1, 2], [0, 2, 3]],
        normals=[(0.0, 0.0, 1.0)] * 6,
        uvs=layers[0],
        extra_uvs=[("Sheet", layers[1])],
    )
    text = fbx_ascii([geometry], [FbxModel(2, "Set", 1, materials=[3])], {3: "Set"})
    (case.folder / "set.fbx").write_text(text, encoding="utf-8")
    case.add_level("set.fbx", Part("a", [], []))
    case.plan["uv"] = {"new": "Sheet", "old": "UVMap"}
    case.run()
    np.testing.assert_array_equal(case.image("ORM")[AT_LEFT], orm[:24, :24])
    case.plan["uv"]["new"] = "Other"
    done = case.start()
    assert "it has UVMap, Sheet" in json.loads(done.stderr)["error"]


def test_islands_of_one_source_on_each_other_are_counted(case: Case) -> None:
    case.source("a", 64, ORM=noise(64))
    here = Part("a", box(0, 0, 24), LEFT)
    case.level(here, Part("a", box(0, 0, 24), LEFT), Part("a", box(32, 0, 24), LEFT))
    # The second shows the same paint. The third does not; the edge of its triangles is not counted.
    assert case.run()["sets"]["near"]["overlapping_texels"] == 24 * 24 - 24


def test_two_runs_write_the_same_bytes(case: Case) -> None:
    two_parts(case, BaseColor=noise(32), Normal=flat(32, 140, 120, 250), ORM=noise(32))
    case.run(out="one")
    case.run(out="two")
    names = sorted(path.name for path in (case.folder / "one").iterdir())
    assert len(names) == 4
    for name in names:
        one, two = (case.folder / out / name for out in ("one", "two"))
        assert one.read_bytes() == two.read_bytes(), name


# ── Refusals ─────────────────────────────────────────────────────────────────────────────────────


def put(*path: str | int, value: Any) -> Callable[[Plan], None]:
    """Sets one value of the plan."""

    def change(plan: Plan) -> None:
        at: Any = plan
        for key in path[:-1]:
            at = at[key]
        at[path[-1]] = value

    return change


WRONG = "0" * 64


@pytest.mark.parametrize(
    ("change", "reason"),
    [
        (put("schema", value="uz/merge-plan/2"), "schema is 'uz/merge-plan/2'"),
        (put("sheets", value=1), "sheets is not known"),
        (put("name", value="../Set"), "name names files"),
        (put("sheet", "size", value=100), "sheet.size must be a power of two"),
        (put("sheet", "size", value=8192), "sheet.size is over 4096"),
        (put("sheet", "size", value=16384), "sheet.size is over 8192"),
        (put("sheet", "gutter_texels", value=2), "sheet.gutter_texels must be"),
        (
            put("sheet", value={"size": 64, "gutter_texels": 4, "far_size": 32}),
            "sheet.gutter_texels is 4, which is 2 on the far sheet",
        ),
        (
            put(
                "sheet",
                value={"size": 64, "gutter_texels": 8, "far_size": 32, "far_from_level": 1},
            ),
            "nothing would show the far set",
        ),
        (put("uv", "old", value="TEXCOORD_0"), "uv.old is the same layer"),
        (put("uv", "old", value="UVSource"), "it has TEXCOORD_0, TEXCOORD_1"),
        (put("levels", 0, "sha256", value=WRONG), "level0.glb is not the file"),
        (put("levels", 0, "ranges", 1, "first", value=3), "leave out the triangles 2 to 2"),
        (put("levels", 0, "ranges", 1, "first", value=1), "more than once the triangles 1 to 1"),
        (put("levels", 0, "ranges", 1, "count", value=3), "has 4 triangles and the ranges cover 5"),
        (put("levels", 0, "ranges", 1, "source", value="c"), "is 'c', which is not in sources"),
        (put("levels", 0, "ranges", 1, "source", value="a"), "sources.b is in no range"),
        (put("sources", "a", "maps", "ORM", "sha256", value=WRONG), "a_ORM.png is not the file"),
        (put("sources", "a", "maps", "Height", value={}), "maps.Height is not a map"),
        (put("sources", "a", "size", value=[16, 16]), "is 32 x 32, larger than sources.a.size"),
        (put("sources", "a", "orm", value=None), "needs sources.a.orm"),
        (put("sources", "a", "orm", "a", value="metallic"), "says the same as another channel"),
        (put("sources", "a", "factors", value={"roughness": 2}), "must be a number from 0 to 1"),
        (put("sources", "b", "maps", value={}), "sources.b has no roughness"),
        (put("dye", value="mask"), "dye_areas are needed"),
        (put("variants", value=[{"name": "Raven"}]), "changes nothing"),
    ],
)
def test_a_plan_that_is_wrong_is_refused(
    case: Case, change: Callable[[Plan], None], reason: str
) -> None:
    two_parts(case, ORM=noise(32))
    change(case.plan)
    assert reason in case.refused()


def test_what_the_files_show_is_refused(case: Case) -> None:
    case.source("a", 32, ORM=noise(32))
    case.source("b", 32, ORM=noise(32))
    whole = box(0, 0, 24)
    case.level(Part("a", whole, LEFT), Part("b", whole, box(20, 4, 24)))
    assert "sources 'a' and 'b' lie on each other" in case.refused()
    case.plan["levels"] = []
    case.level(Part("a", whole, LEFT), Part("b", whole, box(50, 4, 24)))
    assert "the new UV of piece 'B' leaves the sheet" in case.refused()


def light(code: npt.NDArray[Any]) -> npt.NDArray[np.float64]:
    code = code / 255.0
    return np.where(code <= 0.04045, code / 12.92, ((code + 0.055) / 1.055) ** 2.4)


def table_of_hues() -> Image:
    """Two hues: a plain red one, and one that glows, is glossier and all metal at its light end."""
    out = np.full((4, 64, 4), 128, np.int64)
    steps = np.arange(64)
    out[0] = np.stack([steps * 4, steps, steps, 0 * steps], 1)
    out[2] = np.stack([steps, steps * 2, steps * 4, steps * 4], 1)
    out[3, :, 0], out[3, :, 1] = 100, 128 + 2 * steps
    return out


def hued(case: Case, *hues: dict[str, Any]) -> tuple[Image, Image, Image]:
    """Two parts, the first with a dye area on green that covers half of it."""
    paint, orm = noise(32), noise(32, seed=2)
    two_parts(case, BaseColor=paint, ORM=orm)
    mask = np.zeros((32, 32, 3), np.int64)
    mask[:, :12, 1] = 255
    mask[:, 12, 1] = 51
    case.plan["dye_areas"] = [
        {
            "piece": "A",
            "id": "coat",
            "source": "a",
            "mask": case.file("m.png", mask),
            "channel": "g",
        }
    ]
    case.plan["hue_strips"] = case.file("hues.png", table_of_hues())
    case.plan["variants"] = [{"name": "Raven", "hues": list(hues)}]
    return paint, orm, mask


@pytest.mark.parametrize("middle", [None, 0.1])
def test_a_hue_takes_its_place_on_the_strip_from_the_light_of_the_paint(
    case: Case, middle: float | None
) -> None:
    paint, orm, mask = hued(case, {"id": "A", "hues": [0, 2, 0, 0]})
    if middle:
        case.plan["dye_areas"][0]["middle"] = middle
    report = case.run("--variant", "Raven")
    paint, rough = paint[:24, :24], orm[:24, :24] / 255.0
    share = mask[:24, :24, 1:2] / 255.0
    bright = np.maximum(light(paint) @ [0.2126, 0.7152, 0.0722], 1e-6)
    at_middle = middle or np.sort(bright[:, :12].ravel())[24 * 12 // 2]
    assert report["hues"] == [
        {"piece": "A", "id": "coat", "hue": 2, "middle": pytest.approx(at_middle, abs=1e-5)}
    ]
    at = np.clip(0.5 + np.log2(bright / at_middle) / 6, 0, 1) * 63
    step = np.minimum(at.astype(int), 62)
    part = (at - step)[..., None]
    table = table_of_hues()
    seen = np.concatenate([light(table[2, :, :3]), table[2, :, 3:] / 255.0], 1)
    more = np.where(table[3, :, :2] == 128, 0.0, (table[3, :, :2] / 255.0 - 0.5) * 2)
    dye = seen[step] * (1 - part) + seen[step + 1] * part
    shift = more[step] * (1 - part) + more[step + 1] * part
    wanted = light(paint) * (1 - share) + dye[..., :3] * share

    def same(role: str, value: npt.NDArray[np.float64]) -> None:
        got = case.image(role, "out/Raven")[AT_LEFT]
        assert np.abs(light(got) - value).max() < 0.006, role

    same("BaseColor", wanted)
    same("Emissive", dye[..., :3] * dye[..., 3:] * share)
    got = case.image("ORM", "out/Raven")[AT_LEFT] / 255.0
    np.testing.assert_allclose(got[..., 0], rough[..., 0], atol=1e-6)
    np.testing.assert_allclose(
        got[..., 1:], np.clip(rough[..., 1:] + shift * share, 0, 1), atol=0.0021
    )
    assert any("glow" in note for note in report["notes"])


def test_what_has_no_hue_stays_as_painted(case: Case) -> None:
    paint, _, _ = hued(case, {"id": "A", "hues": [0, 1, 0, 0]})
    report = case.run("--variant", "Raven")
    assert report["same_as_base"] == ["ORM"]
    got = case.image("BaseColor", "out/Raven")
    np.testing.assert_array_equal(got[AT_LEFT][:, 13:], paint[:24, 13:24])
    case.run()
    np.testing.assert_array_equal(got[AT_RIGHT], case.image("BaseColor")[AT_RIGHT])


def test_a_hue_that_means_nothing_is_refused(case: Case) -> None:
    hued(case, {"id": "A", "hues": [0, 3, 0, 0]})
    assert "hue 3 of variant 'Raven' is not in hues.png" in case.refused("--variant", "Raven")
    case.plan["variants"][0]["hues"] = [{"id": "A", "hues": [1, 0, 0, 0]}]
    assert "piece 'A' has no dye area on channel r" in case.refused()
    case.plan["variants"][0]["hues"] = [{"id": "A", "hues": [0, 1, 0, 0]}]
    case.plan["dye"] = "mask"
    assert "a set with a dye mask is dyed in the game" in case.refused()
    del case.plan["dye"], case.plan["hue_strips"]
    assert "hue_strips is needed" in case.refused()


def test_a_set_that_is_dyed_has_as_many_areas_as_it_likes(case: Case) -> None:
    hued(case, {"id": "A", "hues": [0, 1, 0, 0]})
    area = case.plan["dye_areas"][0]
    case.plan["dye_areas"] += [{**area, "id": f"more{i}", "channel": "b"} for i in range(5)]
    case.run("--variant", "Raven")


def test_arguments_that_are_wrong_show_the_usage(case: Case) -> None:
    done = subprocess.run(
        [str(case.exe), "merge", "plan.json"], capture_output=True, text=True, check=False
    )
    assert done.returncode == 2
    assert "usage: UzPainter.exe merge <plan.json> --out <dir>" in done.stderr
