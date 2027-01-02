"""Stamps `along` a line of a paint plan (`src/python/PAINT.md`, 10; `src/surface/line.h`): a
picture that repeats or a profile, held to the surface. CPU only."""

from __future__ import annotations

import json
import math
from pathlib import Path

import numpy as np
import numpy.typing as npt
import pytest

from tests.supervisor.test_marks import SIDE, Quad, box, dark, flat, grey, write_mesh
from tests.supervisor.test_paint_plan import Json, codes, paint, painted
from tests.supervisor.test_stamps import height, ink, slopes, tube

__all__ = ["grey"]  # the fixture

MM = SIDE / 200  # texels
BAND = {"shape": "flat", "width_mm": 10, "height_mm": 1}


@pytest.fixture
def band(grey: Json) -> Json:
    """The grey plane with a dark band 10 mm wide and 120 long, up the middle of the sheet."""
    grey["stamps"] = {"Band": {"profile": BAND, "along": {"points": [[0, 0, 0.06], [0, 0, -0.06]]}}}
    grey["regions"][0]["layers"].append(ink("Band"))
    return grey


def laid(painter: Path, folder: Path, plan: Json, name: str = "maps") -> npt.NDArray[np.bool_]:
    painted(painter, folder, plan, "--maps", str(folder / name))
    return dark(folder / name)


def test_a_band_has_its_width_and_ends_where_the_line_does(
    painter: Path, tmp_path: Path, band: Json
) -> None:
    report = painted(painter, tmp_path, band, "--maps", str(tmp_path / "maps"))
    shown = dark(tmp_path / "maps")
    expected = [SIDE / 2 - 5 * MM, SIDE / 2 + 5 * MM, SIDE / 2 - 60 * MM, SIDE / 2 + 60 * MM]
    assert np.abs(np.subtract(box(shown), expected)).max() <= 1
    assert shown.sum() == pytest.approx(1200 * MM * MM, rel=0.08)
    told = report["stamps"][0]
    assert told["lines"] == 1 and told["length_cm"] == pytest.approx(12, abs=0.1)
    assert "sha256" not in told and "placed" not in told


def test_a_picture_points_along_the_line_and_repeats_whole(
    painter: Path, tmp_path: Path, band: Json
) -> None:
    """Dashes in the left half of the picture, in its upper half: 134 mm take seven of 20 mm."""
    picture = np.zeros((80, 40))
    picture[:40, :20] = 1
    height(tmp_path / "masks" / "dash.png", picture)
    dash = {"alpha": "./dash.png", "width_mm": 10, "heights_mm": [0, 1]}
    line = {"points": [[0, 0, 0.067], [0, 0, -0.067]]}
    for name, settings, left, first_is_dark in (
        ("plain", {}, True, False),
        ("flipped", {"flip": True}, False, False),
        ("back", {"along": {"points": line["points"][::-1]}}, False, True),
    ):
        band["stamps"]["Band"] = {**dash, "along": line, **settings}
        report = painted(painter, tmp_path, band, "--maps", str(tmp_path / name))
        shown = dark(tmp_path / name)
        edges = [SIDE / 2 - 5 * MM, SIDE / 2] if left else [SIDE / 2, SIDE / 2 + 5 * MM]
        assert np.abs(np.subtract(box(shown)[:2], edges)).max() <= 1, name
        rows = np.asarray(shown.any(1))
        assert (np.diff(rows.astype(int)) == 1).sum() == 7, name
        assert report["stamps"][0]["placed"] == 7
        # The line begins at the bottom of the sheet, and its picture with the lower half.
        assert rows[round(SIDE / 2 + 64 * MM)] == first_is_dark, name


def test_steps_leave_room_between_the_pictures(painter: Path, tmp_path: Path, band: Json) -> None:
    height(tmp_path / "masks" / "full.png", np.ones((20, 20)))
    full = {"alpha": "./full.png", "width_mm": 6, "heights_mm": [0, 1]}
    points = band["stamps"]["Band"]["along"]["points"]
    band["stamps"]["Band"] = {**full, "along": {"points": points, "step_mm": 20}}
    rows = np.asarray(laid(painter, tmp_path, band).any(1))
    assert (np.diff(rows.astype(int)) == 1).sum() == 6
    assert rows.sum() == pytest.approx(6 * 6 * MM, abs=6)


@pytest.mark.parametrize(("closed", "length"), [(False, 120.0), (True, 240.0)])
def test_a_sharp_corner_is_whole(
    painter: Path, tmp_path: Path, band: Json, closed: bool, length: float
) -> None:
    """Three sides of a square of 60 mm with two corners between them, or all of it."""
    square = [[-0.03, 0, 0.03], [0.03, 0, 0.03], [0.03, 0, -0.03], [-0.03, 0, -0.03]]
    points = square if closed else square[:3]
    band["stamps"]["Band"]["along"] = {"points": points, "closed": closed}
    shown = laid(painter, tmp_path, band)
    assert shown.sum() == pytest.approx(10 * length * MM * MM, rel=0.04)
    corner = round(SIDE / 2 + 34 * MM)  # of the 35 mm that the band reaches
    assert shown[corner, corner]
    # A wide limit makes a curve of it: nothing of the corner is left.
    band["stamps"]["Band"]["along"]["corner"] = 170
    assert not laid(painter, tmp_path, band, "round")[corner, corner]


def test_the_cuts_of_the_uv_do_not_show(painter: Path, tmp_path: Path, band: Json) -> None:
    """The plane in one piece and cut at x = 0: the same texels of a curve that crosses the cut."""
    points = [[-0.06, 0, 0.04, 0.5], [-0.01, 0, 0.0], [0.02, 0, -0.03, 2], [0.06, 0, 0.02]]
    smooth = {"shape": "smooth", "width_mm": 12, "height_mm": 1}
    band["stamps"]["Band"] = {"profile": smooth, "along": {"points": points, "taper_mm": 15}}
    layers = band["regions"][0]["layers"]
    layers.append({"type": "relief", "label": "Relief", "stamp": "Band"})
    whole: list[Quad] = [(flat(-10, 10), (0.125, 0.125, 0.875, 0.875))]
    cut: list[Quad] = [
        (flat(-10, 0), (0.0625, 0.125, 0.4375, 0.875)),
        (flat(0, 10), (0.5625, 0.125, 0.9375, 0.875)),
    ]
    for name, quads in (("whole", whole), ("cut", cut)):
        write_mesh(tmp_path / "plane.obj", quads)
        (tmp_path / "plane.uzp").unlink(missing_ok=True)
        laid(painter, tmp_path, band, name)
    for kind in ("Normal", "BaseColor"):
        one, two = (codes(tmp_path / name, kind)[32:224] for name in ("whole", "cut"))
        pair = [one[:, 32:128] - two[:, 16:112], one[:, 128:224] - two[:, 144:240]]
        assert np.abs(np.concatenate(pair, 1)).max() <= 1, kind
        assert np.ptp(one) > 10, kind


def test_a_line_grows_narrower_and_runs_out(painter: Path, tmp_path: Path, band: Json) -> None:
    along = band["stamps"]["Band"]["along"]
    along["points"] = [[0, 0, 0.06, 1], [0, 0, -0.06, 3]]
    wide = laid(painter, tmp_path, band).sum(1)
    assert wide[round(SIDE / 2 + 58 * MM)] == pytest.approx(10 * MM, abs=2)
    assert wide[SIDE // 2] == pytest.approx(20 * MM, abs=2)
    assert wide[round(SIDE / 2 - 58 * MM)] == pytest.approx(30 * MM, abs=2)
    along.update({"points": [[0, 0, 0.06], [0, 0, -0.06]], "taper_mm": 40})
    wide = laid(painter, tmp_path, band, "taper").sum(1)
    assert wide[SIDE // 2] == pytest.approx(10 * MM, abs=1)
    assert wide[round(SIDE / 2 - 40 * MM)] == pytest.approx(5 * MM, abs=1)
    assert wide[round(SIDE / 2 - 59 * MM)] <= 1


def test_nothing_shows_on_the_back_or_on_a_part_near_by(
    painter: Path, tmp_path: Path, band: Json
) -> None:
    """A plate 2 mm thick, its other side and its wall, and a plane 3 mm over it."""
    quads: list[Quad] = [
        (flat(-10, 10), (0, 0, 0.45, 0.45)),
        ([(10, -0.2, 10), (-10, -0.2, 10), (-10, -0.2, -10), (10, -0.2, -10)], (0.55, 0, 1, 0.45)),
        ([(10, 0, 10), (10, -0.2, 10), (10, -0.2, -10), (10, 0, -10)], (0.46, 0, 0.5, 0.45)),
        (flat(-10, 10, 0.3), (0, 0.55, 0.45, 1)),
    ]
    write_mesh(tmp_path / "plane.obj", quads)
    band["stamps"]["Band"]["along"]["points"] = [[0.095, 0, 0.06], [0.095, 0, -0.06]]
    shown = laid(painter, tmp_path, band)
    own = shown[round(SIDE * 0.55) :, : round(SIDE * 0.455)]
    assert own.sum() > 100 and shown.sum() == own.sum()


def test_a_line_goes_round_a_tube(painter: Path, tmp_path: Path, band: Json) -> None:
    """Four points round a sleeve of 100 mm: the band closes, 10 mm wide all the way."""
    radius = 10 / (2 * math.pi)
    write_mesh(tmp_path / "plane.obj", tube(radius, 64, close=True))
    turns = [math.radians(a) for a in (20, 110, 200, 290)]
    points = [[radius / 100 * math.sin(t), radius / 100 * math.cos(t), 0] for t in turns]
    band["stamps"]["Band"]["along"] = {"points": points, "closed": True, "corner": 120}
    report = painted(painter, tmp_path, band, "--maps", str(tmp_path / "maps"))
    assert report["stamps"][0]["length_cm"] == pytest.approx(10, rel=0.02)
    across = dark(tmp_path / "maps").sum(0)
    assert across.min() >= 10 * MM - 2 and across.max() <= 10 * MM + 2


@pytest.mark.parametrize(
    ("overlap", "low", "high"), [("later", 0.5, 0.5), ("higher", 1, 1), ("sum", 1.5, 1.5)]
)
def test_what_shows_where_lines_cross(
    painter: Path, tmp_path: Path, band: Json, overlap: str, low: float, high: float
) -> None:
    """A band 1 mm high, and one of half its height over it: seen through masks of their heights."""
    lines = [[[0, 0, 0.06], [0, 0, -0.06]], [[-0.06, 0, 0, 0.5], [0.06, 0, 0, 0.5]]]
    band["stamps"]["Band"]["along"] = {"points": lines, "overlap": overlap}
    for name, least in (("over", low - 0.2), ("under", high + 0.2)):
        band["regions"][0]["layers"][-1] = ink("Band", mm=[least - 0.01, least + 0.01])
        assert laid(painter, tmp_path, band, name)[SIDE // 2, SIDE // 2] == (name == "over")


def test_a_line_over_itself_is_crossed_by_its_later_part(
    painter: Path, tmp_path: Path, band: Json
) -> None:
    """A loop whose end, half as wide and high, goes over its beginning."""
    loop = [[-0.06, 0, 0], [0.04, 0, 0], [0.05, 0, -0.04], [0, 0, -0.05], [0, 0, 0.05, 0.5]]
    band["stamps"]["Band"]["along"] = {"points": loop, "corner": 180}
    band["regions"][0]["layers"][-1] = ink("Band", mm=[0.84, 0.86])
    shown = laid(painter, tmp_path, band)
    row = shown[round(SIDE / 2 + 3 * MM)]  # the curve swings out before it turns
    left, right = (round(SIDE / 2 + side * 15 * MM) for side in (-1, 1))
    assert row[left] and row[right], "the beginning is 1 mm high"
    assert (~row[left:right]).sum() == pytest.approx(7.5 * MM, abs=3), "the end lies over it"


@pytest.mark.parametrize("shape", ["round", "smooth", "sharp"])
def test_a_profile_stands_out_and_a_groove_goes_in(
    painter: Path, tmp_path: Path, band: Json, shape: str
) -> None:
    layers = band["regions"][0]["layers"]
    layers[-1] = {"type": "relief", "label": "Relief", "stamp": "Band"}
    for name, tall in (("cord", 2), ("groove", -2)):
        profile = {"shape": shape, "width_mm": 40, "height_mm": tall}
        band["stamps"]["Band"]["profile"] = profile
        painted(painter, tmp_path, band, "--maps", str(tmp_path / name))
        across = slopes(tmp_path / name)[SIDE // 2, :, 0]
        left = across[round(SIDE / 2 - 10 * MM)]
        steep = {"round": 0.1 / math.sqrt(0.75) * 0.5, "smooth": 0.05 * math.pi, "sharp": 0.1}
        assert left == pytest.approx(math.copysign(steep[shape], tall), abs=0.012), name
        assert across[round(SIDE / 2 + 10 * MM)] == pytest.approx(-left, abs=0.02)


def test_points_come_from_a_file_and_mirror(painter: Path, tmp_path: Path, band: Json) -> None:
    lines = [[[0.03, 0, 0.06], [0.03, 0, -0.06]], [[0.07, 0, 0.06], [0.07, 0, -0.06]]]
    (tmp_path / "lines.json").write_text(json.dumps({"points": lines}), encoding="utf-8")
    band["stamps"]["Band"].update({"along": {"file": "lines.json"}, "both": True})
    report = painted(painter, tmp_path, band, "--maps", str(tmp_path / "maps"))
    row = dark(tmp_path / "maps")[SIDE // 2].astype(int)
    assert (np.diff(row) == 1).sum() == 4 and np.array_equal(row, row[::-1])
    assert report["stamps"][0]["lines"] == 4


def test_lines_that_cannot_be_laid_are_said(painter: Path, tmp_path: Path, band: Json) -> None:
    good = band["stamps"]["Band"]
    height(tmp_path / "masks" / "full.png", np.ones((20, 20)))
    full = {"alpha": "./full.png", "width_mm": 6, "heights_mm": [0, 1]}
    points = good["along"]["points"]
    for wrong, what in (
        ({**good, "along": {"points": [[0, 0, 0]]}}, "two different points"),
        ({**good, "along": {"points": [[0, 0, 0], [0, 0.05, 0]]}}, "point 1 is 50.0 mm"),
        ({**good, "along": {"points": [[0, 0], [1, 1]]}}, "three numbers in metres"),
        ({**good, "along": {"closed": True}}, "'points' or a 'file'"),
        ({**good, "along": {"points": points, "step_mm": 5}}, "the same all the way"),
        ({**good, "turn": 10}, "'turn' is not for a line"),
        ({**good, "profile": {**BAND, "shape": "oval"}}, "none of round"),
        ({**good, "profile": {**BAND, "height_mm": 0}}, "'height_mm'"),
        ({**good, "alpha": "./full.png"}, "takes no 'alpha'"),
        ({**full, "along": {"points": points, "step_mm": 3}}, "less than the 6 mm"),
        ({"profile": BAND, "at": [0, 0, 0]}, "'profile' is for 'along'"),
    ):
        band["stamps"]["Band"] = wrong
        result = paint(painter, tmp_path, band)
        assert result.returncode != 0 and what in result.stderr, (what, result.stderr)
    assert not (tmp_path / "plane.uzp").exists()
