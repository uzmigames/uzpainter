"""`UzPainter.exe masks`, the part masks of a mesh (`src/surface/SURFACE.md` §2).

The meshes are closed forms written as OBJ text, one unit a centimetre, and every measure is
compared with its formula at the texel's place. No GPU is involved.
"""

from __future__ import annotations

import json
import math
import subprocess
from collections.abc import Callable, Sequence
from pathlib import Path
from typing import Any

import numpy as np
import pytest

from tools.parity.feasibility import png

SIZE = 128
Point = tuple[float, float, float]
Uv = tuple[float, float]


class Mesh:
    """OBJ text, an object per part."""

    def __init__(self) -> None:
        self.lines: list[str] = []
        self.count = 0
        self.faces = 0

    def part(
        self, name: str, points: Sequence[Point], uvs: Sequence[Uv], triangles: Sequence[Any]
    ) -> None:
        self.lines.append(f"o {name}")
        self.lines += [f"v {x!r} {y!r} {z!r}" for x, y, z in points]
        self.lines += [f"vt {u!r} {v!r}" for u, v in uvs]
        for t in triangles:
            self.lines.append(
                "f " + " ".join(f"{self.count + i + 1}/{self.count + i + 1}" for i in t)
            )
        self.count += len(points)
        self.faces += len(triangles)

    def quad(
        self, name: str, corners: Sequence[Point], box: tuple[float, float, float, float]
    ) -> None:
        """Four corners, counter-clockwise, over the UV box (u0, v0, u1, v1)."""
        u0, v0, u1, v1 = box
        self.part(name, corners, [(u0, v0), (u1, v0), (u1, v1), (u0, v1)], [(0, 1, 2), (0, 2, 3)])

    def cone(
        self,
        name: str,
        height: float,
        radius: float,
        sides: int,
        box: tuple[float, float, float, float],
    ) -> None:
        """An open cone up y: u around it, v from the rim to the point, a point per side."""
        u0, v0, u1, v1 = box
        points: list[Point] = []
        uvs: list[Uv] = []
        for i in range(sides + 1):
            turn = 2 * math.pi * (i % sides) / sides
            points.append((radius * math.cos(turn), 0.0, radius * math.sin(turn)))
            uvs.append((u0 + (u1 - u0) * i / sides, v0))
        for i in range(sides):
            points.append((0.0, height, 0.0))
            uvs.append((u0 + (u1 - u0) * (i + 0.5) / sides, v1))
        self.part(name, points, uvs, [(i + 1, i, sides + 1 + i) for i in range(sides)])

    def write(self, path: Path) -> Path:
        path.write_text("\n".join(self.lines) + "\n", encoding="utf-8")
        return path


Run = Callable[..., dict[str, Any]]


@pytest.fixture
def masks(surface_exe: Path, tmp_path: Path) -> Run:
    """Runs `masks` on a mesh and a list of masks: the report and the images, 0 to 1."""

    def go(
        mesh: Mesh, recipe: list[dict[str, Any]], *more: str, fails: int = 0, padding: int = 4
    ) -> dict[str, Any]:
        path = mesh.write(tmp_path / "mesh.obj")
        text = json.dumps({"schema": "uzpainter/part-masks/1", "masks": recipe})
        (tmp_path / "masks.json").write_text(text, encoding="utf-8")
        out = tmp_path / "out"
        files = [str(path), "--recipe", str(tmp_path / "masks.json"), "--out", str(out)]
        done = subprocess.run(
            [
                str(surface_exe),
                "masks",
                *files,
                "--size",
                str(SIZE),
                "--padding",
                str(padding),
                *more,
            ],
            capture_output=True,
            text=True,
            encoding="utf-8",
            timeout=120,
            check=False,
        )
        assert done.returncode == fails, done.stdout + done.stderr
        if fails:
            assert not out.exists()
            return {"error": done.stderr}
        report = json.loads(done.stdout)
        assert report == json.loads((out / "masks-report.json").read_text(encoding="utf-8"))
        images = {}
        for entry in report["masks"]:
            assert (out / entry["file"]).read_bytes()[24:26] == b"\x10\x00"  # 16 bits, one channel
            image = png.read(out / entry["file"])
            assert image.shape == (SIZE, SIZE, 1)
            images[entry["name"]] = image[..., 0] / 65535.0
        return {"report": report, **images}

    return go


# Texel centres: u rightwards, v upwards, row 0 at the top.
U, V = np.meshgrid((np.arange(SIZE) + 0.5) / SIZE, 1 - (np.arange(SIZE) + 0.5) / SIZE)
HALF_A_CODE = 1.0 / 65535


def square() -> Mesh:
    """`floor`, 10 x 10 cm over the left half of the sheet, and `wall`, as large, at x = 0."""
    mesh = Mesh()
    mesh.quad("floor", [(0, 0, 10), (10, 0, 10), (10, 0, 0), (0, 0, 0)], (0.0, 0.0, 0.5, 1.0))
    mesh.quad("wall", [(0, 0, 0), (0, 0, 10), (0, 10, 10), (0, 10, 0)], (0.5, 0.0, 1.0, 1.0))
    return mesh


def test_near_and_rim_are_distances_in_centimetres(masks: Run) -> None:
    got = masks(
        square(),
        [
            {"name": "near", "on": ["floor"], "near": [4, 0], "to": ["wall"], "linear": True},
            {"name": "eased", "on": ["floor"], "near": [4, 0], "to": ["wa*"]},
            {"name": "rim", "on": ["floor"], "rim": [0, 5], "linear": True},
            {"name": "crease", "rim": [3, 1], "crease_deg": 60, "linear": True},
            {"name": "edge", "on": ["*"], "rim": [3, 1], "linear": True},
            {"name": "both", "near": [4, 0], "to": ["wall"], "times": ["rim"], "minus": ["edge"]},
        ],
    )
    floor = U < 0.5
    x, z = 20 * U, 10 * (1 - V)
    near = np.clip(1 - x / 4, 0, 1) * floor
    np.testing.assert_allclose(got["near"], near, atol=HALF_A_CODE)
    np.testing.assert_allclose(got["eased"], near**2 * (3 - 2 * near), atol=2 * HALF_A_CODE)
    rim = np.minimum(np.minimum(x, 10 - x), np.minimum(z, 10 - z))
    np.testing.assert_allclose(got["rim"], rim / 5 * floor, atol=HALF_A_CODE)
    # The edge the two squares share is a rim of each and of neither of the two together, but it
    # turns by 90 degrees.
    away = np.where(floor, x, 10 * V)
    side = np.where(floor, z, 10 * (2 * U - 1))
    outer = np.minimum(10 - away, np.minimum(side, 10 - side))
    np.testing.assert_allclose(got["edge"], np.clip((3 - outer) / 2, 0, 1), atol=HALF_A_CODE)
    crease = np.clip((3 - np.minimum(outer, away)) / 2, 0, 1)
    np.testing.assert_allclose(got["crease"], crease, atol=HALF_A_CODE)
    eased = np.where(floor, near**2 * (3 - 2 * near), 1.0)
    np.testing.assert_allclose(got["both"], eased * got["rim"] * (1 - got["edge"]), atol=1e-4)
    [first, *_] = got["report"]["masks"]
    assert first["on_share"] == 0.5
    assert first["mean"] == pytest.approx(near[floor].mean(), abs=1e-4)


def test_along_runs_from_the_rim_to_the_point(masks: Run) -> None:
    mesh = Mesh()
    mesh.cone("horn_a", 9.0, 2.0, 24, (0.02, 0.05, 0.48, 0.95))
    mesh.cone("horn_b", 4.0, 1.0, 24, (0.52, 0.05, 0.98, 0.95))
    recipe = [{"name": "along", "on": ["horn_*"], "along": [0, 1], "linear": True}]
    got = masks(mesh, recipe, padding=0)
    inside = got["along"] > 0
    assert inside.mean() > 0.35
    np.testing.assert_allclose(got["along"][inside], ((V - 0.05) / 0.9)[inside], atol=1e-3)
    assert [(p["part"], p["tips"]) for p in got["report"]["masks"][0]["pieces"]] == [
        ("horn_a", 1),
        ("horn_b", 1),
    ]
    lengths = [p["length_cm"] for p in got["report"]["masks"][0]["pieces"]]
    assert lengths == pytest.approx([math.hypot(9, 2), math.hypot(4, 1)], rel=0.01)


def strip(name: str, line: Callable[[float], tuple[float, float]], steps: int, box: Any) -> Mesh:
    """A ribbon 1 cm wide along a line of the plane z, open all around."""
    mesh = Mesh()
    points: list[Point] = []
    uvs: list[Uv] = []
    for i in range(steps + 1):
        x, y = line(i / steps)
        for side in (0, 1):
            points.append((x, y, float(side)))
            uvs.append((box[0] + (box[2] - box[0]) * side, box[1] + (box[3] - box[1]) * i / steps))
    triangles = []
    for i in range(steps):
        a = 2 * i
        triangles += [(a, a + 1, a + 3), (a, a + 3, a + 2)]
    mesh.part(name, points, uvs, triangles)
    return mesh


def test_a_bent_part_with_a_named_root_is_measured_over_its_surface(masks: Run) -> None:
    """Half a ring of 10 cm radius grows from `body` at one end: the way along is the arc, not the
    straight distance; two bodies one at each end give the middle."""

    def ring(t: float) -> tuple[float, float]:
        return 10 * math.cos(math.pi * t), 10 * math.sin(math.pi * t)

    mesh = strip("ring", ring, 64, (0.1, 0.1, 0.4, 0.9))
    mesh.quad(
        "body", [(8, -0.1, 0), (12, -0.1, 0), (12, -0.1, 1), (8, -0.1, 1)], (0.6, 0.1, 0.9, 0.9)
    )
    got = masks(
        mesh, [{"name": "along", "on": ["ring"], "along": [0, 1], "linear": True, "root": ["body"]}]
    )
    way = (V - 0.1) / 0.8
    on = (U > 0.12) & (U < 0.38) & (way > 0.05) & (way < 0.95)
    np.testing.assert_allclose(got["along"][on], way[on], atol=0.03)
    [piece] = got["report"]["masks"][0]["pieces"]
    assert piece["length_cm"] == pytest.approx(10 * math.pi, rel=0.02)


def test_a_fork_has_two_tips(masks: Run) -> None:
    mesh = Mesh()
    points = [(0, 0, 0), (2, 0, 0), (2, 3, 0), (1, 3, 0), (0, 3, 0), (-3, 9, 0), (5, 9, 0)]
    uvs = [((x + 4) / 10, (y + 0.5) / 10) for x, y, _ in points]
    mesh.part("claw", points, uvs, [(0, 1, 3), (1, 2, 3), (0, 3, 4), (4, 3, 5), (3, 2, 6)])
    mesh.quad("paw", [(0, 0, 0), (2, 0, 0), (2, 0, 3), (0, 0, 3)], (0.8, 0.0, 0.95, 0.03))
    got = masks(mesh, [{"name": "tip", "on": ["claw"], "along": [0.8, 1], "root": ["paw"]}])
    assert got["report"]["masks"][0]["pieces"][0]["tips"] == 2

    def at(x: float, y: float) -> float:
        return float(got["tip"][int((1 - (y + 0.5) / 10) * SIZE), int((x + 4) / 10 * SIZE)])

    # 0.36 cm from a tip 9.5 cm away: 0.81 of the range, eased 0.9.
    assert at(-2.8, 8.7) > 0.87 and at(4.8, 8.7) > 0.87 and at(1, 1) == 0


def test_noise_is_of_the_place_not_of_the_uv(masks: Run) -> None:
    grain = {"cm": 2.0, "octaves": 2, "seed": 7}
    recipe = [
        {"name": "noise", "noise": [0, 1], "grain": grain, "linear": True},
        {"name": "other", "noise": [0, 1], "grain": {**grain, "seed": 8}, "linear": True},
        {"name": "veins", "noise": [0, 1], "grain": {**grain, "ridge": True}, "linear": True},
        {
            "name": "ragged",
            "near": [6, 3],
            "to": ["left"],
            "linear": True,
            "break": {**grain, "by": 1.5},
        },
    ]

    def sheet(flip: bool) -> Mesh:
        mesh = Mesh()
        corners = [(0, 0, 0), (10, 0, 0), (10, 10, 0), (0, 10, 0)]
        if flip:
            corners = corners[1:] + corners[:1]
        mesh.quad("plane", corners, (0.0, 0.0, 1.0, 1.0))
        mesh.quad("left", [(0, 0, 0), (0, 10, 0), (0, 10, -1), (0, 0, -1)], (0.0, 0.0, 0.0, 0.0))
        return mesh

    got, turned = masks(sheet(False), recipe), masks(sheet(True), recipe)
    noise = got["noise"]
    np.testing.assert_allclose(np.rot90(turned["noise"], 1), noise, atol=1e-4)
    assert abs(noise.mean() - 0.5) < 0.08 and noise.std() > 0.1
    assert abs(np.corrcoef(noise.ravel(), got["other"].ravel())[0, 1]) < 0.3
    np.testing.assert_allclose(got["veins"], 1 - np.abs(2 * noise - 1), atol=1e-4)
    texel = 10 / SIZE

    def alike(centimetres: float) -> float:
        step = round(centimetres / texel)
        return float(np.corrcoef(noise[:, step:].ravel(), noise[:, :-step].ravel())[0, 1])

    assert alike(0.2) > 0.9 and abs(alike(4.0)) < 0.35
    moved = 10 * U + 1.5 * (2 * noise - 1)
    np.testing.assert_allclose(got["ragged"], np.clip((6 - moved) / 3, 0, 1), atol=1e-3)


def test_a_grain_that_runs_with_the_part(masks: Run) -> None:
    mesh = Mesh()
    mesh.cone("horn", 20.0, 2.0, 32, (0.0, 0.0, 1.0, 1.0))
    grain = {"across_cm": 1, "along_cm": 12, "octaves": 1}
    got = masks(
        mesh, [{"name": "fibre", "on": ["horn"], "noise": [0, 1], "grain": grain, "linear": True}]
    )
    lower = got["fibre"][SIZE // 2 :, SIZE // 4 : 3 * SIZE // 4]
    # Over the same number of texels: 1.6 cm along, where the cone narrows by 0.16 cm, and 0.5 to
    # 1 cm across.
    along = np.abs(lower[10:] - lower[:-10]).mean()
    across = np.abs(lower[:, 10:] - lower[:, :-10]).mean()
    assert across > 2 * along


def test_colours_of_the_id_map_and_named_parts(masks: Run, tmp_path: Path) -> None:
    mesh = Mesh()
    mesh.quad("sheet", [(0, 0, 0), (10, 0, 0), (10, 10, 0), (0, 10, 0)], (0.0, 0.0, 1.0, 1.0))
    identity = np.zeros((256, 256, 3), np.int64)
    identity[:, :64] = (0xC8, 0x14, 0x1E)
    identity[:, 64:] = (0x0A, 0xC8, 0x0A)
    png.write(tmp_path / "id.png", identity, 8)
    near = {"near": [2, 0], "linear": True}
    got = masks(
        mesh,
        [
            {"name": "a", "on": ["#C8141E"], "noise": [-1, -0.5], "grain": {"cm": 1}},
            {"name": "b", "on": ["#0AC80A"], "to": ["#c8141e"], **near},
        ],
        *("--id", str(tmp_path / "id.png")),
    )
    np.testing.assert_array_equal(got["a"], U < 0.25)
    edge = 2.5 - 5 / SIZE  # the last texel centre of the red
    np.testing.assert_allclose(
        got["b"], np.clip(1 - (10 * U - edge) / 2, 0, 1) * (U > 0.25), atol=2e-4
    )
    parts = {"schema": "uzpainter/uv-parts/1", "parts": ["low", "high"], "face_part": [0, 1]}
    (tmp_path / "parts.json").write_text(json.dumps(parts), encoding="utf-8")
    got = masks(
        mesh,
        [{"name": "a", "on": ["high"], "noise": [-1, -0.5], "grain": {"cm": 1}}],
        *("--parts", str(tmp_path / "parts.json")),
    )
    assert got["a"][5, 5] == 1 and got["a"][-5, -5] == 0


def test_the_masks_go_on_beyond_the_islands(masks: Run) -> None:
    mesh = Mesh()
    mesh.quad("sheet", [(0, 0, 0), (10, 0, 0), (10, 10, 0), (0, 10, 0)], (0.25, 0.25, 0.75, 0.75))
    got = masks(
        mesh, [{"name": "x", "rim": [0, 5], "linear": True}, {"name": "all", "rim": [-2, -1]}]
    )
    quarter = SIZE // 4
    assert (got["all"] == 1).sum() == (SIZE // 2) ** 2 + 4 * 4 * SIZE // 2 + 4 * 8
    row = got["x"][SIZE // 2]
    assert (row[quarter - 4 : quarter] == row[quarter]).all() and row[quarter - 5] == 0


def sheet() -> Mesh:
    """10 x 10 cm of the plane z = 0 over the whole sheet: x = 10 U, y = 10 V."""
    mesh = Mesh()
    mesh.quad("sheet", [(0, 0, 0), (10, 0, 0), (10, 10, 0), (0, 10, 0)], (0.0, 0.0, 1.0, 1.0))
    return mesh


def waves(path: Path, height: Callable[[float, float], float], steps: int = 180) -> str:
    """The same plane and 6 cm more on every side, with a height, without UVs, its points closer
    together at one side."""
    at = [22 * (0.6 * i / steps + 0.4 * (i / steps) ** 2) - 6 for i in range(steps + 1)]
    lines = [f"v {x!r} {y!r} {height(x, y)!r}" for y in at for x in at]
    for row in range(steps):
        for column in range(steps):
            a = row * (steps + 1) + column + 1
            b = a + steps + 1
            lines += [f"f {a} {a + 1} {b + 1}", f"f {a} {b + 1} {b}"]
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return str(path)


def test_relief_is_the_height_over_the_smoothed_high(masks: Run, tmp_path: Path) -> None:
    """One implicit step of diffusion by t = size^2 / 2 divides a wave of wave number k by
    1 + k^2 t, whatever the triangles: what is left of 0.05 cm of height is the rest."""
    k, height = 0.5 * math.pi, 0.05
    high = waves(tmp_path / "high.obj", lambda x, y: height * math.cos(k * x))
    recipe: list[dict[str, Any]] = [
        {"name": f"cm_{size}", "relief": [-0.05, 0.05], "size_cm": size, "linear": True}
        for size in (1, 2)
    ]
    recipe += [
        {"name": "furrow", "relief": ["p40", "p5"], "size_cm": 1, "linear": True},
        {"name": "ridge", "relief": ["p60", "p95"], "size_cm": 1, "linear": True},
    ]
    got = masks(sheet(), recipe, "--high", high)
    x, y = 10 * U, 10 * V
    inside = (np.minimum(x, 10 - x) > 1) & (np.minimum(y, 10 - y) > 1)  # off the high's open rim
    wave = np.cos(k * x)
    for size in (1, 2):
        t = k * k * size * size / 2
        relief = (got[f"cm_{size}"] - 0.5) * 0.1
        np.testing.assert_allclose(relief[inside], (height * wave * t / (1 + t))[inside], atol=1e-3)
    assert got["furrow"][inside & (wave < -0.95)].min() > 0.8
    assert got["furrow"][wave > 0].max() == 0 and got["ridge"][wave < 0].max() == 0
    [_, _, furrow, ridge] = got["report"]["masks"]
    all_of_it = (got["cm_1"] - 0.5) * 0.1
    assert furrow["between"] == pytest.approx(np.percentile(all_of_it, [40, 5]), abs=2e-4)
    assert ridge["between"] == pytest.approx(np.percentile(all_of_it, [60, 95]), abs=2e-4)


def test_a_baked_map_between_two_values_or_two_shares(masks: Run, tmp_path: Path) -> None:
    maps = tmp_path / "maps"
    maps.mkdir()
    ramp = np.tile(np.arange(64) * 4, (64, 1))
    png.write(maps / "T_Sheet_AO.png", np.repeat(ramp[..., None], 3, axis=2), 8)
    png.write(maps / "T_Sheet_Thickness.png", np.full((64, 64, 3), 90), 8)
    one = [{"name": "a", "map": [0, 1], "from": "Curvature"}]
    assert "no PNG file" in masks(sheet(), one, "--maps", str(maps), fails=1)["error"]
    got = masks(
        sheet(),
        [
            {"name": "ao", "map": [0, 1], "from": "AO", "linear": True},
            {"name": "crevice", "map": [0.6, 0.2], "from": "ao"},
            {"name": "shares", "map": ["p10", "p90"], "from": "AO", "linear": True},
            {"name": "flat", "map": ["p10", "p90"], "from": "Thickness"},
        ],
        *("--maps", str(maps)),
    )
    ao = np.clip((64 * U - 0.5), 0, 63) * 4 / 255
    np.testing.assert_allclose(got["ao"], ao, atol=2 * HALF_A_CODE)
    crevice = np.clip((0.6 - ao) / 0.4, 0, 1)
    np.testing.assert_allclose(got["crevice"], crevice**2 * (3 - 2 * crevice), atol=1e-4)
    low, high = got["report"]["masks"][2]["between"]
    assert [low, high] == pytest.approx(np.percentile(ao, [10, 90]), abs=2e-3)
    np.testing.assert_allclose(got["shares"], np.clip((ao - low) / (high - low), 0, 1), atol=3e-4)
    assert got["flat"].max() == 0


def test_masks_joined_by_the_largest(masks: Run) -> None:
    way = {"to": ["wall"], "linear": True}
    got = masks(
        square(),
        [
            {"name": "near", "on": ["floor"], "near": [4, 0], **way},
            {"name": "weak", "on": ["floor"], "near": [8, 0], "strength": 0.5, **way},
            {"name": "rim", "on": ["wall"], "rim": [1, 0], "linear": True, "or": ["near", "weak"]},
        ],
    )
    x = 20 * U
    near, weak = (np.clip(1 - x / far, 0, 1) * (U < 0.5) for far in (4, 8))
    np.testing.assert_allclose(got["weak"], weak / 2, atol=HALF_A_CODE)
    floor = U < 0.5
    np.testing.assert_allclose(
        got["rim"][floor], np.maximum(near, weak / 2)[floor], atol=HALF_A_CODE
    )
    edge = np.minimum(np.minimum(10 * V, 10 - 10 * V), np.minimum(20 * U - 10, 20 - 20 * U))
    np.testing.assert_allclose(got["rim"][~floor], np.clip(1 - edge, 0, 1)[~floor], atol=1e-4)


def test_speckle_breaks_the_whole_way_and_keeps_its_ends(masks: Run) -> None:
    way = {"near": [9, 1], "to": ["left"], "linear": True}
    grain = {"cm": 0.25, "octaves": 1, "seed": 3}
    mesh = sheet()
    mesh.quad("left", [(0, 0, 0), (0, 10, 0), (0, 10, -1), (0, 0, -1)], (0.0, 0.0, 0.0, 0.0))
    got = masks(
        mesh,
        [
            {"name": "plain", **way},
            {"name": "spots", **way, "speckle": grain},
            {"name": "half", **way, "speckle": {**grain, "by": 0.5}},
        ],
    )
    plain, spots = got["plain"], got["spots"]
    for end in (0, 1):
        assert (spots[plain == end] == end).all() and (plain == end).any()
    # As many spots as the mask is high, all along the way.
    np.testing.assert_allclose(
        spots.reshape(SIZE, 4, -1).mean(axis=(0, 2)),
        plain.reshape(SIZE, 4, -1).mean(axis=(0, 2)),
        atol=0.06,
    )
    middle = (plain > 0.3) & (plain < 0.7)
    assert np.abs(spots - 0.5)[middle].mean() > 0.35 > 0.12 > np.abs(plain - 0.5)[middle].mean()
    np.testing.assert_allclose(got["half"], (plain + spots) / 2, atol=1e-4)


def test_a_grain_runs_along_the_folds_of_the_high(masks: Run, tmp_path: Path) -> None:
    """Folds along the diagonal x = y: the grain changes little on it and much across it. Without
    folds it runs no way."""

    def runs(high: str) -> float:
        grain = {"folds_cm": 1, "across_cm": 0.4, "along_cm": 5, "octaves": 1}
        recipe = [{"name": "grain", "noise": [0, 1], "grain": grain, "linear": True}]
        noise = masks(sheet(), recipe, "--high", high)["grain"][24:-24, 24:-24]
        along = np.abs(noise[6:, :-6] - noise[:-6, 6:]).mean()  # up is towards row 0
        across = np.abs(noise[6:, 6:] - noise[:-6, :-6]).mean()
        return float(across / along)

    folds = waves(tmp_path / "folds.obj", lambda x, y: 0.05 * math.cos(3 * (x - y) / math.sqrt(2)))
    assert runs(folds) > 3
    assert 0.8 < runs(waves(tmp_path / "flat.obj", lambda x, y: 0.0, steps=8)) < 1.25


GRAIN = {
    "even": [41076, 28635, 25954, 31660, 45265],
    "axes": [17618, 38321, 32186, 39452, 21299],
    "ridge": [42448, 26470, 48561, 57385, 62873],
    "part": [49161, 22702, 17720, 35172, 17855],
}


def test_the_grain_of_a_recipe_never_changes(masks: Run) -> None:
    """Accepted paints are repainted from their recipes: these numbers are what the first version
    of the tool gave."""
    noise = {"noise": [0, 1], "linear": True, "on": ["sheet"]}
    got = masks(
        sheet(),
        [
            {"name": "even", **noise, "grain": {"cm": 2.5, "octaves": 4, "seed": 11}},
            {"name": "axes", **noise, "grain": {"cm": [1, 4, 2], "octaves": 2, "seed": -3}},
            {"name": "ridge", **noise, "grain": {"cm": 3, "ridge": True}},
            {"name": "part", **noise, "grain": {"across_cm": 0.7, "along_cm": 5, "seed": 2}},
        ],
    )
    places = [(3, 5), (40, 100), (64, 64), (90, 17), (120, 121)]
    codes = {name: [round(got[name][at] * 65535) for at in places] for name in GRAIN}
    for name, known in GRAIN.items():
        np.testing.assert_allclose(codes[name], known, atol=1, err_msg=str(codes))


def halves(cut: bool) -> Mesh:
    """`sheet` with two triangles per half of x; `cut`: the halves change places in the UV."""
    first, second = ((0.5, 1.0), (0.0, 0.5)) if cut else ((0.0, 0.5), (0.5, 1.0))
    uvs = [(u, v) for ends in (first, second) for v in (0.0, 1.0) for u in ends]
    points = [(x, y, 0) for ends in ((0, 5), (5, 10)) for y in (0, 10) for x in ends]
    mesh = Mesh()
    mesh.part("sheet", points, uvs, [(0, 1, 3), (0, 3, 2), (4, 5, 7), (4, 7, 6)])
    return mesh


def slope(image: Any) -> Any:
    """How much an image of `sheet` changes per centimetre."""
    down, right = np.gradient(image, 10 / SIZE)
    return np.hypot(down, right)[1:-1, 1:-1]


def test_cells_have_the_size_asked_and_their_borders_a_distance(masks: Run) -> None:
    far = {"cells": [0, 1], "linear": True}
    got = masks(
        sheet(),
        [
            {"name": "net", **far, "net": {"cm": 1, "bend": 0}},
            {"name": "wide", "cells": [0, 3], "linear": True, "net": {"cm": 3, "bend": 0}},
            {"name": "half", **far, "net": {"cm": 1, "bend": 0, "open": 0.5}},
            {"name": "none", **far, "net": {"cm": 1, "bend": 0, "open": 1}},
            {"name": "other", **far, "net": {"cm": 1, "bend": 0, "seed": 1}},
            {"name": "bent", **far, "net": {"cm": 1}},
            {"name": "long", **far, "net": {"cm": [0.5, 2, 1], "bend": 0}},
        ],
    )
    net = got["net"]
    count = {entry["name"]: entry.get("cells") for entry in got["report"]["masks"]}
    assert 85 <= count["net"] <= 120  # 100 cm2
    # A distance changes by one per centimetre, and by less only over a crease.
    wide = slope(3 * got["wide"])
    assert (np.abs(wide - 1) < 0.01).mean() > 0.75
    assert np.abs(np.diff(3 * got["wide"])).max() < 1.001 * 10 / SIZE
    assert net.min() < 0.05 and 0.3 < net.max() < 0.95
    # A border that is left out only takes away, and half of the border texels are.
    border = net < 0.08
    assert (got["half"] >= net - HALF_A_CODE).all()
    assert 0.35 < (got["half"][border] < 0.08).mean() < 0.65
    assert (got["none"] == 1).all()
    assert np.abs(got["other"] - net).mean() > 0.1 and np.abs(got["bent"] - net).mean() > 0.05
    # Bent, a line is as wide as before.
    assert 0.8 < (got["bent"] < 0.08).mean() / border.mean() < 1.3
    # Drawn out up the sheet: a way across meets four times the borders that a way up does.
    lines = (got["long"] < 0.08).astype(int)
    assert np.abs(np.diff(lines, axis=1)).mean() > 2 * np.abs(np.diff(lines, axis=0)).mean()


def test_cells_and_veins_have_no_seams_and_no_threads(
    masks: Run, monkeypatch: pytest.MonkeyPatch
) -> None:
    tree = {"cm": 1.5, "thick_cm": [0.1, 0.4], "points": [[0, 5, 0]]}
    recipe = [
        {"name": "net", "cells": [0, 1], "linear": True, "net": {"cm": 1.2, "open": 0.2}},
        {"name": "tree", "veins": [4, 0], "linear": True, "tree": tree},
    ]
    whole, cut = masks(halves(cut=False), recipe), masks(halves(cut=True), recipe)
    monkeypatch.setenv("UZP_THREADS", "1")
    alone = masks(halves(cut=False), recipe)
    for name in ("net", "tree"):
        np.testing.assert_array_equal(alone[name], whole[name])
        moved = np.roll(cut[name], SIZE // 2, axis=1)
        np.testing.assert_allclose(moved, whole[name], atol=2e-3, err_msg=name)
        assert whole[name].std() > 0.1
    # The two halves are one surface: a vein goes over x = 5 cm to reach the second.
    assert whole["report"]["masks"][1]["tree"]["reached"] == 1


def test_veins_are_one_tree_thinner_away_from_its_trunk(masks: Run) -> None:
    tree = {"cm": 1.5, "thick_cm": [0.08, 0.5], "points": [[0, 5, 0]], "seed": 4}
    got = masks(
        sheet(),
        [
            {"name": "far", "veins": [0, 8], "linear": True, "tree": tree},
            {"name": "vein", "veins": [1.6, 0.8], "tree": tree},
            {"name": "faint", "veins": [1.6, 0.8], "tree": {**tree, "thin": 0.25}},
            {"name": "other", "veins": [1.6, 0.8], "tree": {**tree, "seed": 5}},
        ],
    )
    entry = {e["name"]: e for e in got["report"]["masks"]}["far"]["tree"]
    assert entry["trunks"] == 1 and entry["reached"] == 1
    # Ends 1.5 cm apart at the least: some 30 on 100 cm2, less the twigs that were cut.
    assert 12 <= entry["ends"] <= 50 and entry["length_cm"] > 40
    vein, faint = got["vein"], got["faint"]
    assert 0.05 < (vein > 0.5).mean() < 0.35
    assert np.abs(got["other"] - vein).mean() > 0.05
    # Beside a vein the measure grows by one per half of its thickness.
    radii = 8 * got["far"][1:-1, 1:-1]
    beside = (radii > 2) & (radii < 6)
    x = 10 * U[1:-1, 1:-1]
    half = 1 / np.maximum(slope(8 * got["far"]), 1e-9)
    trunk, twigs = (np.median(half[beside & where]) for where in (x < 1.5, x > 8.5))
    assert 0.25 >= trunk > 1.4 * twigs and twigs > 0.03
    # The faint tree is the same one, a quarter as high where it is thinnest and never higher.
    on = vein > 0.99
    share = faint[on] / vein[on]
    assert (faint <= vein + HALF_A_CODE).all() and share.min() >= 0.25 - 1e-4 and share.max() > 0.5


def test_veins_grow_from_a_part_or_a_colour_and_only_where_the_mask_is(
    masks: Run, tmp_path: Path
) -> None:
    identity = np.zeros((256, 256, 3), np.int64)
    identity[:, :64] = (0xC8, 0x14, 0x1E)
    identity[:, 64:] = (0x0A, 0xC8, 0x0A)
    png.write(tmp_path / "id.png", identity, 8)
    tree = {"cm": 1, "thick_cm": [0.1, 0.3], "from": ["#C8141E"], "trunks_cm": 3}
    got = masks(
        sheet(),
        [{"name": "a", "on": ["#0AC80A"], "veins": [1.6, 0.8], "tree": tree}],
        *("--id", str(tmp_path / "id.png")),
    )
    entry = got["report"]["masks"][0]["tree"]
    assert entry["trunks"] >= 2 and entry["reached"] == 1
    assert (got["a"][:, U[0] < 0.25] == 0).all() and got["a"][:, U[0] > 0.25].max() == 1
    # Of two sheets that do not touch, one has no way to the trunk.
    mesh = square()
    mesh.quad("far", [(50, 0, 0), (60, 0, 0), (60, 10, 0), (50, 10, 0)], (0.0, 0.0, 0.0, 0.0))
    alone = masks(
        mesh,
        [{"name": "a", "on": ["floor"], "veins": [2, 0], "tree": {**tree, "from": ["far"]}}],
    )
    assert alone["report"]["masks"][0]["tree"]["reached"] == 0 and alone["a"].max() == 0


def test_a_round_profile_is_that_of_a_tube(masks: Run) -> None:
    way = {"near": [3, 0], "to": ["wall"], "on": ["floor"]}
    got = masks(
        square(), [{"name": "tube", **way, "round": True}, {"name": "way", **way, "linear": True}]
    )
    # A quarter of a circle: as high as it is at the middle, and steep where it leaves the surface.
    np.testing.assert_allclose(got["tube"], np.sqrt(1 - (1 - got["way"]) ** 2), atol=5e-3)


def test_around_is_the_distance_from_a_line(masks: Run) -> None:
    ring = {"around": [5, 0], "linear": True}
    got = masks(
        square(),
        [
            {"name": "floor", "on": ["floor"], **ring, "axis": [0, -2, 0]},
            {"name": "placed", "on": ["floor"], **ring, "axis": [0, 1, 0], "centre": [2, 40, 3]},
            {"name": "aslant", "on": ["floor"], **ring, "axis": [1, 0, 0]},
        ],
    )
    x, z = 20 * U, 10 - 10 * V
    on = U < 0.5
    for name, away in (
        ("floor", np.hypot(x - 5, z - 5)),  # the middle of the part
        ("placed", np.hypot(x - 2, z - 3)),
        ("aslant", np.abs(z - 5)),
    ):
        np.testing.assert_allclose(got[name], np.clip(1 - away / 5, 0, 1) * on, atol=1e-4)


@pytest.mark.parametrize(
    ("mask", "says"),
    [
        ({"name": "a", "on": ["nothing"], "rim": [0, 1]}, "no part is called so"),
        ({"name": "a", "rim": [1, 1]}, "two different values"),
        ({"name": "a", "rim": [0, 1], "near": [0, 1], "to": ["wall"]}, "needs one of along"),
        ({"name": "a", "near": [0, 1]}, "needs near and to together"),
        ({"name": "a", "noise": [0, 1]}, "needs a grain"),
        ({"name": "a", "noise": [0, 1], "grain": {"across_cm": 1}}, "both across_cm and along_cm"),
        ({"name": "a", "rim": [0, 1], "break": {"cm": 1}}, "needs by"),
        ({"name": "a", "rim": [0, 1], "times": ["b"]}, "not a mask above it"),
        ({"name": "a/b", "rim": [0, 1]}, "more than letters"),
        ({"name": "a", "on": ["#12"], "rim": [0, 1]}, "no ID map is given"),
        ({"name": "a", "rim": [0, 1], "colour": 3}, "masks[0].colour is not known"),
        ({"name": "a", "rim": [0, "p5"]}, "which only relief, map and noise take"),
        ({"name": "a", "relief": [0, "5%"], "size_cm": 1}, 'a percentage like "p5"'),
        ({"name": "a", "relief": [0, 1]}, "needs relief and size_cm together"),
        ({"name": "a", "relief": [0, 1], "size_cm": 1}, "none is given (--high)"),
        ({"name": "a", "map": [0, 1]}, "needs map and from together"),
        ({"name": "a", "map": [0, 1], "from": "AO"}, "no folder of maps is given (--maps)"),
        ({"name": "a", "noise": [0, 1], "grain": {"cm": 1, "folds_cm": 2}}, "along the folds"),
        ({"name": "a", "rim": [0, 1], "speckle": {"cm": 1, "by": 2}}, "must be from 0 to 1"),
        ({"name": "a", "cells": [0, 1]}, "needs cells and net together"),
        ({"name": "a", "cells": [0, 1], "net": {"open": 1}}, "needs cm, the size of a cell"),
        ({"name": "a", "cells": [0, 1], "net": {"cm": 0.001}}, "net.cm is too small"),
        ({"name": "a", "veins": [1, 0], "tree": {"cm": 1}}, "and thick_cm"),
        ({"name": "a", "veins": [1, 0], "tree": {"cm": 0.001, "thick_cm": [1, 2]}}, "the least is"),
        (
            {"name": "a", "veins": [1, 0], "tree": {"cm": 1, "thick_cm": [2, 1]}},
            "must be from 2.0 to",
        ),
        ({"name": "a", "around": [1, 0]}, "needs around and axis together"),
        ({"name": "a", "around": [1, 0], "axis": [0, 0, 0]}, "has no direction"),
        ({"name": "a", "rim": [1, 0], "round": True, "linear": True}, "both linear and round"),
    ],
)
def test_what_a_recipe_may_not_say(masks: Run, mask: dict[str, Any], says: str) -> None:
    assert says in masks(square(), [mask], fails=1)["error"]


def test_a_closed_part_alone_has_no_root(masks: Run) -> None:
    mesh = Mesh()
    points = [(0, 0, 0), (1, 0, 0), (0, 1, 0), (0, 0, 1)]
    mesh.part(
        "stone",
        points,
        [(0, 0), (1, 0), (0, 1), (1, 1)],
        [(0, 2, 1), (0, 1, 3), (0, 3, 2), (1, 2, 3)],
    )
    error = masks(mesh, [{"name": "a", "along": [0, 1]}], fails=1)["error"]
    assert "'stone', which is closed and alone" in error


def test_usage(surface_exe: Path) -> None:
    for args in ([], ["mesh.obj"], ["mesh.obj", "--recipe", "a", "--out", "b", "--size", "ten"]):
        done = subprocess.run(
            [surface_exe, "masks", *args], capture_output=True, text=True, check=False
        )
        assert done.returncode == 2 and "usage: UzPainter.exe masks" in done.stderr
