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
