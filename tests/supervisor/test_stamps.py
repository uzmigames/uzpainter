"""The `stamps` of a paint plan (`src/python/PAINT.md`; `src/surface/stamps.h`): a grey picture of
heights laid on the model at its true size, which layers use as a mask and as relief. CPU only."""

from __future__ import annotations

import hashlib
import json
import math
from itertools import pairwise
from pathlib import Path

import cv2
import numpy as np
import numpy.typing as npt
import pytest

from tests.supervisor.test_marks import SIDE, Quad, box, dark, flat, grey, write_mesh
from tests.supervisor.test_paint_plan import Json, codes, image, paint, painted

__all__ = ["grey"]  # the fixture

TEXEL_MM = 200 / SIDE


def height(path: Path, picture: npt.NDArray[np.float64]) -> None:
    """A grey picture of 16 bits, 0 to 1."""
    path.parent.mkdir(parents=True, exist_ok=True)
    assert cv2.imwrite(str(path), np.asarray(np.rint(picture * 65535), np.uint16))


@pytest.fixture
def half(tmp_path: Path, grey: Json) -> Json:
    """The grey plane with a dark layer under a stamp of 40 x 20 mm, 1 mm high in its left half."""
    picture = np.zeros((40, 80))
    picture[:, :40] = 1
    height(tmp_path / "masks" / "half.png", picture)
    grey["stamps"] = {"Half": stamp()}
    grey["regions"][0]["layers"].append(ink("Half"))
    return grey


def stamp(**settings: object) -> Json:
    own = {"alpha": "./half.png", "width_mm": 40, "heights_mm": [0, 1]}
    return {**own, "at": [0.02, 0, 0.01], "up": [0, 0, -1], **settings}


def ink(name: str, **settings: object) -> Json:
    mask = {"type": "stamp", "name": name, **settings}
    return {"type": "fill", "label": f"Ink {name}", "color": [20] * 3, "mask": mask}


def slopes(folder: Path) -> npt.NDArray[np.float64]:
    """How steep the normal map is, to the right and up, mm on mm."""
    toward = (codes(folder, "Normal")[..., :3] - 127) / 127.5  # 127 is level: rounded down
    return np.asarray(-toward[..., :2] / toward[..., 2:])


@pytest.mark.parametrize(
    ("settings", "expected"),
    [
        # 2 cm right of the middle and 1 cm below it; a millimetre is 1.28 texels.
        ({}, [[128, 153.6, 128, 153.6]]),
        ({"flip": True}, [[153.6, 179.2, 128, 153.6]]),
        ({"turn": 90}, [[140.8, 166.4, 140.8, 166.4]]),
        ({"size": 2}, [[102.4, 153.6, 115.2, 166.4]]),
        ({"length_mm": 40}, [[128, 153.6, 115.2, 166.4]]),
        ({"both": True}, [[128, 153.6, 128, 153.6], [102.4, 128, 128, 153.6]]),
    ],
)
def test_a_stamp_lies_where_the_plan_says(
    painter: Path, tmp_path: Path, half: Json, settings: Json, expected: list[list[float]]
) -> None:
    half["stamps"]["Half"].update(settings)
    report = painted(painter, tmp_path, half, "--maps", str(tmp_path / "maps"))
    shown = dark(tmp_path / "maps")
    whole = np.array(expected)
    middle = [whole[:, 0].min(), whole[:, 1].max(), whole[:, 2].min(), whole[:, 3].max()]
    assert np.abs(np.subtract(box(shown), middle)).max() <= 1.5, box(shown)
    area = sum((right - left) * (low - top) for left, right, top, low in expected)
    assert abs(shown.sum() / area - 1) < 0.1
    assert len(report["stamps"]) == len(expected)
    assert report["stamps"][0]["texel_mm"] == pytest.approx(TEXEL_MM, abs=0.01)
    png = (tmp_path / "masks" / "half.png").read_bytes()
    assert report["stamps"][0]["sha256"] == hashlib.sha256(png).hexdigest()


def test_the_relief_is_as_high_as_the_alpha_says(painter: Path, tmp_path: Path, grey: Json) -> None:
    """A dome 1 mm high and 40 wide, over relief that stays; `size` scales it whole, `depth` up."""
    y, x = np.mgrid[0:160, 0:160] / 80 - 1 + 1 / 160
    dome = np.clip(1 - x**2 - y**2, 0, 1) ** 2
    height(tmp_path / "masks" / "dome.png", dome)
    grey["regions"][0]["layers"].append({"type": "relief", "label": "Dome", "stamp": "Dome"})
    grey["size"] = SIDE
    top = np.abs(np.gradient(dome, 40 / 160, axis=1)).max()
    for name, settings, steep in (
        ("plain", {}, top),
        ("larger", {"size": 2}, top),
        ("lower", {"depth": 0.5}, top / 2),
        ("in", {"depth": -1}, top),
    ):
        own = {"alpha": "./dome.png", "width_mm": 40, "heights_mm": [0, 1], "at": [0, 0, 0]}
        grey["stamps"] = {"Dome": {**own, "up": [0, 0, -1], **settings}}
        painted(painter, tmp_path, grey, "--maps", str(tmp_path / name))
        found = slopes(tmp_path / name)
        assert np.ptp(found[..., 0]) / 2 == pytest.approx(steep, abs=0.006), name
        # The left side of a dome goes up to the right, and the left side of a dent down.
        left = found[SIDE // 2, SIDE // 2 - 12, 0]
        assert (left > 0) == (name != "in"), (name, left)
        assert np.abs(found[:20]).max() < 0.02


def test_relief_under_a_stamp_stays(painter: Path, tmp_path: Path, grey: Json) -> None:
    """A level alpha lifts the fine relief below it and changes no slope but at its edge."""
    fine = np.zeros((SIDE, SIDE), np.uint8)
    fine[:, ::8] = fine[:, 1::8] = fine[:, 2::8] = fine[:, 3::8] = 40
    image(tmp_path / "masks" / "H.png", fine)
    height(tmp_path / "masks" / "level.png", np.ones((8, 8)))
    layers = grey["regions"][0]["layers"]
    layers.append({"type": "relief", "label": "Fine", "map": "H.png"})
    painted(painter, tmp_path, grey, "--maps", str(tmp_path / "before"))
    grey["stamps"] = {"Level": stamp(alpha="./level.png", at=[0, 0, 0])}
    layers.append({"type": "relief", "label": "Level", "stamp": "Level"})
    painted(painter, tmp_path, grey, "--maps", str(tmp_path / "after"))
    one, two = codes(tmp_path / "before", "Normal"), codes(tmp_path / "after", "Normal")
    assert np.ptp(one[..., 0]) > 20
    inside = (slice(128 - 20, 128 + 20), slice(128 - 20, 128 + 20))
    assert np.abs(one[inside] - two[inside]).max() <= 1
    assert np.abs(one[:90] - two[:90]).max() <= 1


def test_smooth_takes_the_painted_relief_away(painter: Path, tmp_path: Path, half: Json) -> None:
    """Metal on cloth: under the mask of the stamp the weave is gone, and beside it it stays."""
    fine = np.zeros((SIDE, SIDE), np.uint8)
    fine[:, ::2] = 20
    image(tmp_path / "masks" / "H.png", fine)
    grey, dark_ink = half["regions"][0]["layers"]
    half["regions"][0]["layers"] = [
        grey,
        {"type": "relief", "label": "Weave", "map": "H.png"},
        {**dark_ink, "smooth": 1},
    ]
    # Where the plan adds to the height, as it does for a plate of metal.
    half["stamps"]["Half"].update({"at": [0, 0, 0], "width_mm": 80})
    painted(painter, tmp_path, half, "--maps", str(tmp_path / "maps"))
    steep = np.abs(slopes(tmp_path / "maps")[..., 0])
    assert steep[115:141, 82:122].max() < 0.01
    assert steep[115:141, 134:174].max() > 0.02


def test_no_seam_between_two_islands(painter: Path, tmp_path: Path, grey: Json) -> None:
    """The plane in one piece and cut at x = 0 into two islands: the same texels."""
    y, x = np.mgrid[0:80, 0:80] / 40 - 1
    bump = np.exp(-4 * (x**2 + y**2)) * 0.8 + 0.1 * x * np.exp(-4 * (x**4 + y**4)) + 0.05
    height(tmp_path / "masks" / "bump.png", bump)
    own = {"alpha": "./bump.png", "width_mm": 60, "heights_mm": [0, 1], "at": [0, 0, 0]}
    grey["stamps"] = {"Bump": {**own, "up": [0, 0, -1], "turn": 20}}
    layers = grey["regions"][0]["layers"]
    layers += [ink("Bump"), {"type": "relief", "label": "Bump", "stamp": "Bump"}]
    whole: list[Quad] = [(flat(-10, 10), (0.125, 0.125, 0.875, 0.875))]
    cut: list[Quad] = [
        (flat(-10, 0), (0.0625, 0.125, 0.4375, 0.875)),
        (flat(0, 10), (0.5625, 0.125, 0.9375, 0.875)),
    ]
    for name, quads in (("whole", whole), ("cut", cut)):
        write_mesh(tmp_path / "plane.obj", quads)
        (tmp_path / "plane.uzp").unlink(missing_ok=True)
        painted(painter, tmp_path, grey, "--maps", str(tmp_path / name))
    for kind in ("Normal", "BaseColor"):
        one, two = (codes(tmp_path / name, kind)[32:224] for name in ("whole", "cut"))
        pair = [one[:, 32:128] - two[:, 16:112], one[:, 128:224] - two[:, 144:240]]
        assert np.abs(np.concatenate(pair, 1)).max() <= 1, kind


def tube(radius: float, sides: int, close: bool) -> list[Quad]:
    """A tube along Z, 20 cm long, that faces out; its front at the top of the circle. The
    sheet holds the way round it, or the front half of it when `close` is false."""
    turn = 2 * math.pi if close else math.pi
    at = [-turn / 2 + turn * i / sides for i in range(sides + 1)]
    quads: list[Quad] = []
    for i, (a, b) in enumerate(pairwise(at)):
        (ax, ay), (bx, by) = (
            (round(radius * math.sin(t), 9) + 0.0, round(radius * math.cos(t), 9)) for t in (a, b)
        )
        corners = [(ax, ay, 10.0), (bx, by, 10.0), (bx, by, -10.0), (ax, ay, -10.0)]
        quads.append((corners, (i / sides, 0, (i + 1) / sides, 1)))
    return quads


def test_a_stamp_goes_round_a_tube_without_a_stretch(
    painter: Path, tmp_path: Path, half: Json
) -> None:
    """Round a sleeve 10 cm round, 40 mm are 40 mm along the cloth and not across it."""
    radius = 10 / (2 * math.pi)
    write_mesh(tmp_path / "plane.obj", tube(radius, 64, close=True))
    at = {"at": [0, radius / 100, 0], "up": [0, 0, -1], "width_mm": 60, "bend": 180}
    half["stamps"]["Half"].update(at)
    painted(painter, tmp_path, half, "--maps", str(tmp_path / "maps"))
    left, right, _, _ = box(dark(tmp_path / "maps"))
    # 30 mm of the 100 round it, from the middle of the sheet to the left.
    assert right == pytest.approx(SIDE / 2, abs=1.5)
    assert right - left == pytest.approx(SIDE * 30 / 100, abs=2)
    # And no farther than the surface faces the way it does under the middle.
    half["stamps"]["Half"]["bend"] = 45
    painted(painter, tmp_path, half, "--maps", str(tmp_path / "bent"))
    left, right, _, _ = box(dark(tmp_path / "bent"))
    assert SIDE * 35 / 360 - 3 <= right - left <= SIDE * 45 / 360 + 3


def test_a_stamp_keeps_its_size_on_a_ball(painter: Path, tmp_path: Path, half: Json) -> None:
    """20 mm on a ball of 10 cm: a surface that bends both ways, no more than 3 % off."""
    radius, n, reach = 5.0, 24, 0.8
    at = [-reach + 2 * reach * i / n for i in range(n + 1)]

    def point(u: float, v: float) -> tuple[float, float, float]:
        out = np.array([math.tan(u), 1.0, -math.tan(v)])
        x, y, z = radius * out / np.linalg.norm(out)
        return float(x), float(y), float(z)

    quads: list[Quad] = []
    for i in range(n):
        for j in range(n):
            (a, b), (c, d) = at[i : i + 2], at[j : j + 2]
            corners = [point(a, c), point(b, c), point(b, d), point(a, d)]
            quads.append((corners, (i / n, j / n, (i + 1) / n, (j + 1) / n)))
    write_mesh(tmp_path / "plane.obj", quads)
    height(tmp_path / "masks" / "half.png", np.ones((40, 40)))
    half["stamps"]["Half"].update({"at": [0, radius / 100, 0], "width_mm": 20})
    painted(painter, tmp_path, half, "--maps", str(tmp_path / "maps"))
    shown = dark(tmp_path / "maps")
    left, right, top, low = box(shown)
    side = math.degrees(20 / (10 * radius)) / math.degrees(2 * reach) * SIDE
    assert shown[SIDE // 2].sum() == pytest.approx(side, rel=0.03, abs=1.5)
    assert shown[:, SIDE // 2].sum() == pytest.approx(side, rel=0.03, abs=1.5)
    assert abs((left + right) / 2 - SIDE / 2) <= 1.5 and abs((top + low) / 2 - SIDE / 2) <= 1.5


def test_nothing_is_printed_on_a_part_near_by(painter: Path, tmp_path: Path, half: Json) -> None:
    quads: list[Quad] = [
        (flat(-10, 10), (0, 0, 0.45, 0.45)),
        (flat(-10, 10, 0.3), (0, 0.55, 0.45, 1)),
    ]
    write_mesh(tmp_path / "plane.obj", quads)
    painted(painter, tmp_path, half, "--maps", str(tmp_path / "maps"))
    shown = dark(tmp_path / "maps")
    assert shown[SIDE // 2 + 16 :, :116].sum() > 50
    assert shown.sum() == shown[SIDE // 2 + 16 :, :116].sum()


def test_a_mask_reads_heights(painter: Path, tmp_path: Path, grey: Json) -> None:
    """A ramp from -1 to 3 mm: the thread over the cloth, the hole under it, and the edge cut."""
    ramp = np.repeat(np.linspace(0, 1, 160)[None], 80, 0)
    height(tmp_path / "masks" / "ramp.png", ramp)
    own = {"alpha": "./ramp.png", "width_mm": 100, "heights_mm": [-1, 3], "at": [0, 0, 0]}
    grey["stamps"] = {"Ramp": {**own, "up": [0, 0, -1]}}
    layers = grey["regions"][0]["layers"]
    for between, low, high in (([2, 2.01], 75, 100), ([0, -0.01], 0, 25)):
        layers[1:] = [ink("Ramp", mm=between)]
        painted(painter, tmp_path, grey, "--maps", str(tmp_path / "maps"))
        left, right, _, _ = box(dark(tmp_path / "maps"))
        assert [left, right] == pytest.approx([64 + 1.28 * low, 64 + 1.28 * high], abs=2)
    # Two cuts of one stamp in one plan are two masks.
    layers[1:] = [ink("Ramp", mm=[2, 2.01]), {**ink("Ramp", mm=[0, -0.01]), "label": "Holes"}]
    painted(painter, tmp_path, grey, "--maps", str(tmp_path / "both"))
    shown = dark(tmp_path / "both")[SIDE // 2]
    assert shown[66:94].all() and not shown[100:156].any() and shown[162:190].all()


def test_an_alpha_of_a_library_has_its_own_size(painter: Path, tmp_path: Path, half: Json) -> None:
    folder = tmp_path / "alphas" / "Metal" / "Plate"
    height(folder / "height.png", np.ones((16, 32)))
    about = {"name": "Plate", "width_mm": 40, "length_mm": 20, "low_mm": 0, "high_mm": 0.5}
    (folder / "alpha.json").write_text(json.dumps(about), encoding="utf-8")
    half["alphas"] = "alphas"
    for name in ("Plate", "Metal/Plate"):
        half["stamps"]["Half"] = {"alpha": name, "at": [0, 0, 0], "up": [0, 0, -1]}
        painted(painter, tmp_path, half, "--maps", str(tmp_path / "maps"))
        found = box(dark(tmp_path / "maps"))
        assert found == pytest.approx([102.4, 153.6, 115.2, 140.8], abs=1.5)


def test_stamps_that_cannot_be_laid_are_said(painter: Path, tmp_path: Path, half: Json) -> None:
    (tmp_path / "alphas").mkdir()
    half["alphas"] = "alphas"
    wrong: list[tuple[Json, str]] = [
        (stamp(alpha="Rivet"), "'width_mm' is for a picture of your own"),
        ({"alpha": "Rivet", "at": [0, 0, 0]}, "no alpha 'Rivet'"),
        ({"alpha": "./half.png", "at": [0, 0, 0]}, "needs 'width_mm' and 'heights_mm'"),
        (stamp(heights_mm=[1, 1]), "two different heights"),
        (stamp(size=0), "'size' must be above 0"),
        (stamp(alpha="./none.png"), "none.png"),
        (stamp(at=[0, 0.05, 0]), "50.0 mm from the mesh"),
        (stamp(up=[0, 1, 0]), "'up' points along"),
        (stamp(tile=3), "tile"),
    ]
    for given, told in wrong:
        half["stamps"]["Half"] = given
        run = paint(painter, tmp_path, half)
        assert run.returncode != 0 and told in run.stderr, (told, run.stderr)
        assert not (tmp_path / "plane.uzp").exists()
    # A height map holds 2 mm on this plane: too little for the relief, and no matter to a mask.
    half["stamps"]["Half"] = stamp(size=2.5)
    painted(painter, tmp_path, half)
    (tmp_path / "plane.uzp").unlink()
    layers = half["regions"][0]["layers"]
    layers.append({"type": "relief", "label": "Half", "stamp": "Half"})
    run = paint(painter, tmp_path, half)
    assert run.returncode != 0 and "1.25 times deeper than a height map" in run.stderr
    half["stamps"] = {}
    run = paint(painter, tmp_path, half)
    assert run.returncode != 0 and "no stamp 'Half'" in run.stderr


def test_stamps_come_and_go_without_a_trace(painter: Path, tmp_path: Path, half: Json) -> None:
    layers = half["regions"][0]["layers"]
    plain = {**half, "stamps": {}, "regions": [{**half["regions"][0], "layers": layers[:1]}]}
    painted(painter, tmp_path, plain, "--maps", str(tmp_path / "before"))
    layers.append({"type": "relief", "label": "Half", "stamp": "Half"})
    painted(painter, tmp_path, half, "--maps", str(tmp_path / "maps"))
    assert dark(tmp_path / "maps").any()
    again = painted(painter, tmp_path, half, "--only", "Skin", "--maps", str(tmp_path / "again"))
    assert again["kept"] == []
    painted(painter, tmp_path, plain, "--maps", str(tmp_path / "after"))
    for file in (tmp_path / "before").glob("*.png"):
        assert file.read_bytes() == (tmp_path / "after" / file.name).read_bytes(), file.name
    for file in (tmp_path / "maps").glob("*.png"):
        assert file.read_bytes() == (tmp_path / "again" / file.name).read_bytes(), file.name
