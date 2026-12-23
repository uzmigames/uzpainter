"""`UzPainter.exe transfer`, painted maps for a mesh with other UVs (`src/surface/SURFACE.md` §3).

The meshes are squares whose UV boxes sit on whole texels, so what a texel should take is a texel
of the source, or the mean of some, and the comparison is exact. No GPU is involved.
"""

from __future__ import annotations

import json
import subprocess
from collections.abc import Callable
from pathlib import Path
from typing import Any

import numpy as np
import numpy.typing as npt
import pytest

from tests.surface.test_masks import Mesh
from tools.parity.feasibility import png

SIZE = 64
HALF = SIZE // 2
Image = npt.NDArray[np.int64]
Run = Callable[..., dict[str, Any]]
FLOOR = [(0, 0, 10), (10, 0, 10), (10, 0, 0), (0, 0, 0)]
WALL = [(0, 0, 0), (0, 0, 10), (0, 10, 10), (0, 10, 0)]


def painted() -> Mesh:
    """Two squares of 10 cm that meet at a right angle: `floor` in the lower left quarter of the
    sheet, `wall` in the upper right one."""
    mesh = Mesh()
    mesh.quad("floor", FLOOR, (0.0, 0.0, 0.5, 0.5))
    mesh.quad("wall", WALL, (0.5, 0.5, 1.0, 1.0))
    return mesh


def on_the_floor(image: Image) -> Image:
    return image[HALF:, :HALF]


def on_the_wall(image: Image) -> Image:
    return image[:HALF, HALF:]


def normals(depth: int) -> Image:
    """Unit vectors around the straight one, as codes."""
    x, y = np.random.default_rng(3).uniform(-0.6, 0.6, (2, SIZE, SIZE))
    vectors = np.stack([x, y, np.sqrt(1 - x * x - y * y)], -1)
    return np.asarray(np.rint((vectors * 0.5 + 0.5) * (2**depth - 1)), np.int64)


@pytest.fixture
def transfer(surface_exe: Path, tmp_path: Path) -> Run:
    """Runs `transfer` from one mesh with its maps to another: the report and the images."""

    def go(
        source: Mesh, target: Mesh, maps: dict[str, tuple[Image, int]], *more: str, fails: int = 0
    ) -> dict[str, Any]:
        (tmp_path / "maps").mkdir(exist_ok=True)
        for name, (image, depth) in maps.items():
            png.write(tmp_path / "maps" / f"{name}.png", image, depth)
        out = tmp_path / "out"
        paths = [str(target.write(tmp_path / "to.obj")), "--out", str(out)]
        paths += ["--from", str(source.write(tmp_path / "from.obj")), "--maps"]
        done = subprocess.run(
            [str(surface_exe), "transfer", *paths, str(tmp_path / "maps"), *more],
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
        assert report == json.loads((out / "transfer-report.json").read_text(encoding="utf-8"))
        assert [entry["file"] for entry in report["maps"]] == [f"{name}.png" for name in maps]
        return {"report": report} | {name: png.read(out / f"{name}.png") for name in maps}

    return go


def test_the_same_mesh_gives_the_same_maps_back(transfer: Run) -> None:
    rng = np.random.default_rng(1)
    maps = {
        "T_A_AO": (rng.integers(0, 256, (SIZE, SIZE, 1)), 8),
        "T_A_BaseColor": (rng.integers(0, 256, (SIZE, SIZE, 3)), 8),
        "T_A_Emissive": (rng.integers(0, 256, (SIZE, SIZE, 4)), 8),
        "T_A_Height": (rng.integers(0, 65536, (SIZE, SIZE, 1)), 16),
        "T_A_Normal": (normals(8), 8),
        "T_B_Normal": (normals(16), 16),
    }
    got = transfer(painted(), painted(), maps, "--normal-format", "directx", "--padding", "0")
    for name, (image, _) in maps.items():
        np.testing.assert_array_equal(on_the_floor(got[name]), on_the_floor(image), err_msg=name)
        np.testing.assert_array_equal(on_the_wall(got[name]), on_the_wall(image), err_msg=name)
    assert (got["T_A_BaseColor"][:HALF, :HALF] == 0).all()
    assert (got["T_A_Normal"][:HALF, :HALF] == (128, 128, 255)).all()
    report = got["report"]
    assert (report["coverage"], report["missed"], report["samples"]) == (1.0, 0, 1)
    assert report["texels"] == 2 * HALF * HALF and report["distance_cm"]["max"] == 0
    assert [entry["kind"] for entry in report["maps"]] == [
        "data",
        "colour",
        "colour",
        "data",
        "normal",
        "normal",
    ]
    assert [entry["bits"] for entry in report["maps"]] == [8, 8, 8, 16, 8, 16]


@pytest.mark.parametrize("green", ["opengl", "directx"])
def test_a_turned_uv_turns_the_picture_and_its_normals(transfer: Run, green: str) -> None:
    """The floor goes to the upper left quarter turned by 90 degrees, the wall to the lower right
    one mirrored. A normal keeps its direction in space, so its code turns with the sheet."""
    target = Mesh()
    target.quad("floor", FLOOR[1:] + FLOOR[:1], (0.0, 0.5, 0.5, 1.0))
    target.quad("wall", WALL, (1.0, 0.0, 0.5, 0.5))
    colour = np.random.default_rng(2).integers(0, 256, (SIZE, SIZE, 3))
    normal = normals(16)
    maps = {"A_BaseColor": (colour, 8), "A_Normal": (normal, 16)}
    got = transfer(painted(), target, maps, "--normal-format", green, "--padding", "0")

    # u of the turned floor is what was v: the first column was the rightmost, read upwards.
    def turned(image: Image) -> Image:
        return np.rot90(on_the_floor(image), -1)

    def mirrored(image: Image) -> Image:
        return on_the_wall(image)[:, ::-1]

    np.testing.assert_array_equal(got["A_BaseColor"][:HALF, :HALF], turned(colour))
    np.testing.assert_array_equal(got["A_BaseColor"][HALF:, HALF:], mirrored(colour))
    x, y, z = np.moveaxis(turned(normal), -1, 0)
    # The sheet turned clockwise: what pointed up it now points right, with green up.
    was_up, was_right = (y, x) if green == "opengl" else (65535 - y, x)
    now = [was_up, 65535 - was_right] if green == "opengl" else [was_up, was_right]
    np.testing.assert_allclose(got["A_Normal"][:HALF, :HALF], np.stack([*now, z], -1), atol=1)
    x, y, z = np.moveaxis(mirrored(normal), -1, 0)
    np.testing.assert_allclose(
        got["A_Normal"][HALF:, HALF:], np.stack([65535 - x, y, z], -1), atol=1
    )


def test_a_smaller_sheet_takes_the_mean_as_light(transfer: Run) -> None:
    colour = np.random.default_rng(4).integers(0, 256, (SIZE, SIZE, 3))
    data = np.random.default_rng(5).integers(0, 256, (SIZE, SIZE, 3))
    maps = {"A_BaseColor": (colour, 8), "A_ORM": (data, 8)}
    got = transfer(painted(), painted(), maps, "--size", str(HALF))
    assert got["report"]["samples"] == 4 and got["A_ORM"].shape == (HALF, HALF, 3)

    def mean(image: npt.NDArray[np.float64]) -> npt.NDArray[np.float64]:
        rows = image[HALF:, :HALF].reshape(HALF // 2, 2, HALF // 2, 2, 3)
        return np.asarray(rows.mean((1, 3)))

    code = colour / 255
    light = mean(np.where(code <= 0.04045, code / 12.92, ((code + 0.055) / 1.055) ** 2.4))
    code = np.where(light <= 0.0031308, light * 12.92, 1.055 * light ** (1 / 2.4) - 0.055)
    lower_left = (slice(HALF // 2, None), slice(None, HALF // 2))
    np.testing.assert_allclose(got["A_BaseColor"][lower_left], code * 255, atol=0.501)
    np.testing.assert_allclose(got["A_ORM"][lower_left], mean(data.astype(float)), atol=0.501)


def test_what_faces_away_or_is_too_far_is_not_taken(transfer: Run) -> None:
    """A plate has a face above and one below in the same place. The target is the face above,
    3 mm over it and 2.5 cm longer, and another square with nothing near. Texels are of one size."""
    source = Mesh()
    source.quad("above", FLOOR, (0.0, 0.0, 0.5, 0.5))
    source.quad("below", FLOOR[::-1], (0.5, 0.5, 1.0, 1.0))
    colour = np.zeros((SIZE, SIZE, 3), np.int64)
    colour[HALF:], colour[:HALF] = (200, 10, 10), (10, 200, 10)
    target = Mesh()
    target.quad("plate", [(x * 1.25, 0.3, z) for x, _, z in FLOOR], (0.0, 0.0, 0.625, 0.5))
    target.quad("lost", [(x, y + 50, z) for x, y, z in FLOOR], (0.0, 0.5, 0.5, 1.0))
    maps = {"A_BaseColor": (colour, 8)}
    got = transfer(source, target, maps, "--within", "0.5", "--padding", "2")
    image, report = got["A_BaseColor"], got["report"]
    # 0.4 cm beyond the edge and 0.3 over it is as far as it goes: 2 texels of 0.3125 cm.
    row = image[-1]
    reach = HALF + int(0.4 / 0.3125 + 0.5)
    assert (row[: reach + 2] == (200, 10, 10)).all() and (row[reach + 2 :] == 0).all()
    missed = (40 - reach) * HALF
    assert report["missed"] == missed + HALF * HALF
    assert report["missed_objects"] == [
        {"missed": missed, "object": "plate", "of": 40 * HALF},
        {"missed": HALF * HALF, "object": "lost", "of": HALF * HALF},
    ]
    assert report["distance_cm"]["median"] == pytest.approx(0.3, abs=1e-4)
    assert report["distance_cm"]["max"] <= 0.5


def test_a_sunken_piece_keeps_its_own_paint(transfer: Run) -> None:
    """An eyelid of the target sank from 1 cm over the socket to 0.4: the socket is nearer than
    the eyelid it was. The brow above them has no counterpart, so it takes what is nearest."""

    def eye(over: float) -> Mesh:
        mesh = Mesh()
        mesh.quad("socket", FLOOR, (0.0, 0.0, 0.5, 0.5))
        mesh.quad("lid", [(x, over, z) for x, _, z in FLOOR], (0.5, 0.0, 1.0, 0.5))
        return mesh

    colour = np.zeros((SIZE, SIZE, 3), np.int64)
    colour[HALF:, :HALF], colour[HALF:, HALF:] = (90, 10, 10), (250, 120, 0)
    target = eye(0.4)
    target.quad("brow", [(4 + x / 4, 0.9, 4 + z / 4) for x, _, z in FLOOR], (0.0, 0.5, 0.5, 1.0))
    got = transfer(eye(1.0), target, {"A_BaseColor": (colour, 8)}, "--within", "1")
    image, report = got["A_BaseColor"], got["report"]
    assert (image[HALF:, :HALF] == (90, 10, 10)).all()
    assert (image[HALF:, HALF:] == (250, 120, 0)).all()
    assert (image[:HALF, :HALF] == (250, 120, 0)).all()
    assert report["pieces"] == {"of": 3, "paired": 2}
    assert report["distance_cm"]["max"] == pytest.approx(0.6, abs=1e-4)


def test_what_it_refuses(transfer: Run, tmp_path: Path) -> None:
    colour = np.zeros((SIZE, SIZE, 3), np.int64)
    far = Mesh()
    far.quad("floor", [(x + 500, y, z) for x, y, z in FLOOR], (0.0, 0.0, 0.5, 0.5))
    maps = {"A_BaseColor": (colour, 8)}
    assert "in the same place" in transfer(painted(), far, maps, fails=1)["error"]
    over = transfer(painted(), painted(), maps, "--out", str(tmp_path / "maps"), fails=1)
    assert "over the ones" in over["error"]
    maps = {"A_Normal": (normals(8), 8)}
    assert "opengl (up)" in transfer(painted(), painted(), maps, fails=1)["error"]
    odd = transfer(painted(), painted(), maps, "--normal-format", "up", fails=1)
    assert "opengl or directx, not up" in odd["error"]


def test_usage(surface_exe: Path) -> None:
    for args in ([], ["mesh.obj"], ["mesh.obj", "--from", "a", "--maps", "b"]):
        done = subprocess.run(
            [surface_exe, "transfer", *args], capture_output=True, text=True, check=False
        )
        assert done.returncode == 2 and "usage: UzPainter.exe transfer" in done.stderr
