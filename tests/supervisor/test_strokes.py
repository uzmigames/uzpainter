"""The `strokes` of a brush in a paint plan (`src/python/PAINT.md`, 10; `src/surface/line.h`): a tip
printed along ways on the surface, whose paint builds up. CPU only."""

from __future__ import annotations

import json
import math
import subprocess
from pathlib import Path

import numpy as np
import numpy.typing as npt
import pytest

from tests.supervisor.test_marks import SIDE, Quad, box, flat, grey, write_mesh
from tests.supervisor.test_paint_plan import Json, codes, image, paint, painted
from tests.supervisor.test_stamps import height, slopes, tube

__all__ = ["grey"]  # the fixture

MM = SIDE / 200  # texels
UP = [[0, 0, 0.05], [0, 0, -0.05]]
Amounts = npt.NDArray[np.float64]


def metal(name: str, **mask: object) -> Json:
    """A layer whose amount the map of the metal shows."""
    own = {"type": "stamp", "name": name, **mask}
    return {"type": "fill", "label": f"Metal {name}", "metal": 1, "mask": own}


@pytest.fixture
def brush(tmp_path: Path, grey: Json) -> Json:
    """The grey plane with one stroke, 100 mm up the middle, of a hard round tip of 10 mm."""
    y, x = np.mgrid[0:128, 0:128] / 64 - 1 + 1 / 128
    height(tmp_path / "masks" / "round.png", (x**2 + y**2 < 1).astype(np.float64))
    grey["stamps"] = {"Paint": tipped(points=UP, every=0.1, flow=1)}
    grey["regions"][0]["layers"].append(metal("Paint"))
    return grey


def tipped(**strokes: object) -> Json:
    tip = {"alpha": "./round.png", "width_mm": 10, "heights_mm": [0, 1]}
    return {**tip, "strokes": strokes}


def amounts(painter: Path, folder: Path, plan: Json, name: str = "maps") -> Amounts:
    painted(painter, folder, plan, "--maps", str(folder / name))
    return np.asarray(codes(folder / name, "ORM")[..., 2] / 255)


def test_a_stroke_is_as_wide_as_its_tip_with_round_ends(
    painter: Path, tmp_path: Path, brush: Json
) -> None:
    report = painted(painter, tmp_path, brush, "--maps", str(tmp_path / "maps"))
    paint_there = codes(tmp_path / "maps", "ORM")[..., 2] / 255
    shown = paint_there > 0.5
    expected = [SIDE / 2 - 5 * MM, SIDE / 2 + 5 * MM, SIDE / 2 - 55 * MM, SIDE / 2 + 55 * MM]
    assert np.abs(np.subtract(box(shown), expected)).max() <= 1
    assert paint_there.sum() == pytest.approx((1000 + 25 * math.pi) * MM * MM, rel=0.02)
    [told] = report["stamps"]
    assert told["strokes"] == 1 and told["placed"] == 101 and "sha256" in told
    assert told["length_cm"] == pytest.approx(10, abs=0.1)


def test_paint_builds_up_in_a_stroke_and_from_one_to_the_next(
    painter: Path, tmp_path: Path, brush: Json
) -> None:
    """Two prints lie on each place of a stroke of `every` 0.5, and two strokes cross."""
    middle = round(SIDE / 2)
    away = middle + round(30 * MM)
    brush["stamps"]["Paint"] = tipped(points=UP, every=0.5, flow=0.4)
    one = amounts(painter, tmp_path, brush)
    seen = one[middle - 40 : middle + 40, middle - 1 : middle + 1]
    assert np.median(seen) == pytest.approx(1 - 0.6**2, abs=0.02)

    across = [[-0.05, 0, 0], [0.05, 0, 0]]
    brush["stamps"]["Paint"] = tipped(points=[UP, across], every=0.05, flow=0.9, most=0.5)
    two = amounts(painter, tmp_path, brush)
    assert two[away, middle] == pytest.approx(0.5, abs=0.01)
    assert two[middle, away] == pytest.approx(0.5, abs=0.01)
    assert two[middle, middle] == pytest.approx(0.75, abs=0.01)


def test_the_pressure_changes_the_width_and_the_paint(
    painter: Path, tmp_path: Path, brush: Json
) -> None:
    points = [[0, 0, 0.05, 1], [0, 0, -0.05, 0.4]]
    high, low = (round(SIDE / 2 - side * 50 * MM) for side in (1, -1))
    thin = amounts(painter, tmp_path, {**brush, "stamps": {"Paint": tipped(points=points, flow=1)}})
    widths = (thin[[low, high]] > 0.5).sum(1) / MM
    assert widths[0] == pytest.approx(10, abs=1) and widths[1] == pytest.approx(4, abs=1)

    press = {"size": 0, "flow": 1}
    own = tipped(points=points, every=10, flow=1, pressure=press)
    faint = amounts(painter, tmp_path, {**brush, "stamps": {"Paint": own}})
    assert faint[low, SIDE // 2] == pytest.approx(1, abs=0.01)
    assert faint[high, SIDE // 2] == pytest.approx(0.4, abs=0.01)


def test_a_stroke_takes_paint_away(painter: Path, tmp_path: Path, brush: Json) -> None:
    across = [[-0.05, 0, 0], [0.05, 0, 0]]
    brush["stamps"]["Paint"] = tipped(points=UP, erase=across, every=0.1, flow=1)
    left = amounts(painter, tmp_path, brush)[:, SIDE // 2]
    assert left[round(SIDE / 2 - 4 * MM) : round(SIDE / 2 + 4 * MM)].max() < 0.01
    assert left[round(SIDE / 2 + 20 * MM)] == 1 and left[round(SIDE / 2 - 20 * MM)] == 1


def test_the_tip_points_along_the_way_and_turns(painter: Path, tmp_path: Path, brush: Json) -> None:
    """A tip that is whole in its left half: to the left of a way up the sheet, or over it."""
    picture = np.zeros((40, 40))
    picture[:, :20] = 1
    height(tmp_path / "masks" / "round.png", picture)
    for name, settings, left, right in (
        ("plain", {}, 5, 0),
        ("flipped", {"flip": True}, 0, 5),
        ("turned", {"turn": 180}, 0, 5),
        ("aside", {"turn": 90}, 5, 5),
    ):
        brush["stamps"]["Paint"] = {**tipped(points=UP, every=0.1, flow=1), **settings}
        row = amounts(painter, tmp_path, brush, name)[SIDE // 2] > 0.5
        sides = [row[: SIDE // 2].sum() / MM, row[SIDE // 2 :].sum() / MM]
        assert sides == pytest.approx([left, right], abs=0.9), name


def test_a_stroke_goes_over_a_cut_of_the_uv_and_round_a_tube(
    painter: Path, tmp_path: Path, brush: Json
) -> None:
    points = [[-0.06, 0, 0.04, 0.5], [-0.01, 0, 0.0], [0.02, 0, -0.03], [0.06, 0, 0.02]]
    brush["stamps"]["Paint"] = tipped(points=points, flow=0.3, taper_mm=10, vary={"place_mm": 2})
    whole: list[Quad] = [(flat(-10, 10), (0.125, 0.125, 0.875, 0.875))]
    cut: list[Quad] = [
        (flat(-10, 0), (0.0625, 0.125, 0.4375, 0.875)),
        (flat(0, 10), (0.5625, 0.125, 0.9375, 0.875)),
    ]
    shown = []
    for name, quads in (("whole", whole), ("cut", cut)):
        write_mesh(tmp_path / "plane.obj", quads)
        (tmp_path / "plane.uzp").unlink(missing_ok=True)
        shown.append(amounts(painter, tmp_path, brush, name)[32:224])
    one, two = shown
    pair = [one[:, 32:128] - two[:, 16:112], one[:, 128:224] - two[:, 144:240]]
    assert np.abs(np.concatenate(pair, 1)).max() <= 2 / 255 and one.max() > 0.6

    radius = 10 / (2 * math.pi)
    write_mesh(tmp_path / "plane.obj", tube(radius, 64, close=True))
    (tmp_path / "plane.uzp").unlink()
    turns = [math.radians(a) for a in (0, 120, 240, 360)]
    points = [[radius / 100 * math.sin(t), radius / 100 * math.cos(t), 0] for t in turns]
    brush["stamps"]["Paint"] = tipped(points=points, every=0.1, flow=1)
    across = (amounts(painter, tmp_path, brush) > 0.5).sum(0)
    assert np.abs(across - 10 * MM).max() <= 2


def test_strokes_fill_a_region_along_a_way(painter: Path, tmp_path: Path, brush: Json) -> None:
    """20 mm up the sheet and 2 mm wide, in the left half alone; the same with one thread."""
    ids = np.zeros((SIDE, SIDE, 3), np.uint8)
    ids[:, : SIDE // 2, 0], ids[:, SIDE // 2 :, 1] = 255, 255
    image(tmp_path / "id.png", ids)
    layers = brush["regions"][0]["layers"]
    other = {"name": "Other", "id": [0, 255, 0], "layers": layers[:1]}
    brush["regions"] = [{**brush["regions"][0], "id": [255, 0, 0]}, other]
    fill = {"apart_mm": 14, "length_mm": 20, "way": [0, 0, -1]}
    brush["stamps"]["Paint"] = {**tipped(fill=fill, every=0.5, flow=1), "size": 0.2}
    plain = amounts(painter, tmp_path, brush)
    assert plain[:, SIDE // 2 + 3 :].max() == 0
    wide = (plain > 0.5).any(0).mean()
    down = (plain[:, :120] > 0.5).sum(0).max()
    assert wide > 0.3 and down > 20 * MM
    steps = [np.abs(np.diff(plain[20:-20, 8:110], axis=axis)).sum() for axis in (0, 1)]
    assert steps[1] > 4 * steps[0]

    brush["stamps"]["Paint"]["strokes"]["fill"] |= {"turn": 90}
    turned = amounts(painter, tmp_path, brush)
    steps = [np.abs(np.diff(turned[20:-20, 8:110], axis=axis)).sum() for axis in (0, 1)]
    assert steps[0] > 4 * steps[1]

    command = [str(painter), "--threads", "1", "paint", str(tmp_path / "plan.json"), "--out"]
    command += [str(tmp_path / "one.uzp"), "--maps", str(tmp_path / "one")]
    subprocess.run(command, check=True, capture_output=True, timeout=300)
    assert (codes(tmp_path / "one", "ORM") == codes(tmp_path / "maps", "ORM")).all()


def test_each_stroke_has_a_number_of_its_own(painter: Path, tmp_path: Path, brush: Json) -> None:
    """Two layers share the strokes: what the one has of each, the other has not."""
    ways = [[[x, 0, 0.05], [x, 0, -0.05]] for x in np.linspace(-0.07, 0.07, 8).round(3).tolist()]
    brush["stamps"]["Paint"] = tipped(points=ways, every=0.1, flow=1)
    layers = brush["regions"][0]["layers"]
    shares = []
    for chance in ([0, 1], [1, 0]):
        layers[-1] = metal("Paint", chance=chance)
        row = amounts(painter, tmp_path, brush)[SIDE // 2]
        shares.append(row[[round((way[0][0] * 1000 + 100) * MM) for way in ways]])
    assert np.abs(sum(shares) - 1).max() <= 2 / 255
    assert np.ptp(shares[0]) > 0.4 and len(set(shares[0].tolist())) == 8


def test_paint_has_a_thickness(painter: Path, tmp_path: Path, brush: Json) -> None:
    """A soft tip of 1 mm leaves a ridge: it rises on one side and falls on the other."""
    brush["stamps"]["Paint"] = tipped(points=UP, every=0.1, flow=1, height_mm=1)
    relief = {"type": "relief", "label": "Relief", "stamp": "Paint"}
    brush["regions"][0]["layers"].append(relief)
    painted(painter, tmp_path, brush, "--maps", str(tmp_path / "maps"))
    row = slopes(tmp_path / "maps")[SIDE // 2, :, 0]
    assert row[: SIDE // 2].max() > 0.3 and row[SIDE // 2 :].min() < -0.3


def test_strokes_that_cannot_be_laid_are_said(painter: Path, tmp_path: Path, brush: Json) -> None:
    good = brush["stamps"]["Paint"]
    fill = {"apart_mm": 5, "length_mm": 10}
    for wrong, what in (
        (tipped(), "'points' or a 'file'"),
        (tipped(points=[[0, 0, 0]]), "two different points"),
        (tipped(points=UP, every=0), "at least 0.01"),
        (tipped(points=UP, height_mm=0), "'height_mm' is not 0"),
        (tipped(points=UP, fill=fill), "takes no 'points'"),
        (tipped(fill={"apart_mm": 5}), "'length_mm', above 0"),
        (tipped(points=UP, vary={"length": 0.5}), "'length' of 'vary' is for 'fill'"),
        ({**tipped(fill=fill), "both": True}, "'both' is for strokes with points"),
        ({**good, "depth": 2}, "'depth' is not for strokes"),
        ({**good, "at": [0, 0, 0]}, "needs one of 'at'"),
    ):
        brush["stamps"]["Paint"] = wrong
        result = paint(painter, tmp_path, brush)
        assert result.returncode != 0 and what in result.stderr, (what, result.stderr)
    brush["stamps"]["Paint"] = {**tipped(), "at": [0, 0, 0]}
    del brush["stamps"]["Paint"]["strokes"]
    brush["regions"][0]["layers"][-1] = metal("Paint", chance=[0, 1])
    result = paint(painter, tmp_path, brush)
    assert result.returncode != 0 and "'chance' is for 'strokes'" in result.stderr
    assert json.loads((tmp_path / "plan.json").read_text())["stamps"]
    assert not (tmp_path / "plane.uzp").exists()
