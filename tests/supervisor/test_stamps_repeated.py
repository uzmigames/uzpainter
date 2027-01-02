"""`repeat` and `scatter` of the `stamps` of a paint plan (`src/python/PAINT.md`, section 10;
`src/surface/pattern.h`): one alpha laid many times over a region. CPU only."""

from __future__ import annotations

import json
import math
from pathlib import Path

import cv2
import numpy as np
import numpy.typing as npt
import pytest

from tests.supervisor.test_marks import SIDE, Quad, dark, flat, grey, write_mesh
from tests.supervisor.test_paint_plan import Json, codes, image, paint, painted
from tests.supervisor.test_stamps import height, ink, tube

__all__ = ["grey"]  # the fixture

ALPHAS = Path(__file__).resolve().parents[2] / "assets" / "alphas"


def centres(shown: npt.NDArray[np.bool_]) -> tuple[npt.NDArray[np.float64], npt.NDArray[np.int64]]:
    """The middle (x, y) of every spot, in texels, and how many texels each has."""
    _, _, stats, middles = cv2.connectedComponentsWithStats(shown.astype(np.uint8), connectivity=8)
    return np.asarray(middles[1:] + 0.5), np.asarray(stats[1:, 4], np.int64)


@pytest.fixture
def dots(tmp_path: Path, grey: Json) -> Json:
    """The grey plane with a dark layer under round plates of 10 mm, 1 mm high."""
    y, x = np.mgrid[0:64, 0:64] / 32 - 1 + 1 / 64
    height(tmp_path / "masks" / "dot.png", (x**2 + y**2 < 1).astype(np.float64))
    grey["stamps"] = {"Dots": plates(repeat={"step_mm": [25, 25]})}
    grey["regions"][0]["layers"].append(ink("Dots", mm=[0.4, 0.6]))
    return grey


def plates(**settings: object) -> Json:
    own = {"alpha": "./dot.png", "width_mm": 10, "heights_mm": [0, 1], "up": [0, 0, -1]}
    return {**own, **settings}


def test_a_grid_has_its_steps_in_millimetres(painter: Path, tmp_path: Path, dots: Json) -> None:
    """25 mm are 32 texels; one lies on the middle of the plane, and every second row is moved."""
    maps = ("--maps", str(tmp_path / "maps"))
    [told] = painted(painter, tmp_path, dots, *maps)["stamps"]
    spots, sizes = centres(dark(tmp_path / "maps"))
    whole = spots[sizes > 120]
    assert np.abs((whole - SIDE / 2) / 32 - np.rint((whole - SIDE / 2) / 32)).max() * 32 < 0.6
    assert len(whole) == 49 and told["placed"] == 81 and told["parts"] == 1
    assert sizes.max() == pytest.approx(math.pi * 6.4**2, rel=0.08)

    dots["stamps"]["Dots"]["repeat"] |= {"shift": 0.5, "whole": True}
    [told] = painted(painter, tmp_path, dots, *maps)["stamps"]
    spots, sizes = centres(dark(tmp_path / "maps"))
    assert len(spots) == told["placed"] == 4 * 8 + 3 * 7 and sizes.min() > 110
    rows = np.rint((spots[:, 1] - SIDE / 2) / 32).astype(int)
    moved = (spots[:, 0] - SIDE / 2) / 32 - 0.5 * (rows % 2)
    assert np.abs(moved - np.rint(moved)).max() * 32 < 0.6


def test_the_ones_that_differ_come_from_the_seed(painter: Path, tmp_path: Path, dots: Json) -> None:
    vary = {"size": 0.4, "turn": 180, "place_mm": 4}
    dots["stamps"]["Dots"]["repeat"] |= {"amount": 0.6, "vary": vary, "whole": True}
    shown = {}
    for name, seed in (("one", 3), ("again", 3), ("other", 4)):
        dots["stamps"]["Dots"]["repeat"]["seed"] = seed
        (tmp_path / "plane.uzp").unlink(missing_ok=True)
        painted(painter, tmp_path, dots, "--maps", str(tmp_path / name))
        shown[name] = dark(tmp_path / name)
    assert (shown["one"] == shown["again"]).all() and (shown["one"] != shown["other"]).any()
    spots, sizes = centres(shown["one"])
    assert 20 <= len(spots) <= 40
    assert sizes.max() / sizes.min() > 2.5
    off = (spots - SIDE / 2) / 32
    far = np.abs(off - np.rint(off)) * 25
    assert 2 < far.max() < 4.5


def test_a_region_is_kept_and_its_border_respected(
    painter: Path, tmp_path: Path, dots: Json
) -> None:
    """Two regions side by side: a pattern stays in its own, and `whole` leaves out the cut ones."""
    ids = np.zeros((SIDE, SIDE, 3), np.uint8)
    ids[:, : SIDE // 2, 0], ids[:, SIDE // 2 :, 2] = 255, 255
    image(tmp_path / "id.png", ids)
    other = {"name": "Other", "id": "#0000FF", "layers": dots["regions"][0]["layers"][:1]}
    dots["regions"].append(other)
    dots["stamps"]["Dots"]["repeat"] = {"step_mm": [15, 15], "whole": True}
    [told] = painted(painter, tmp_path, dots, "--maps", str(tmp_path / "maps"))["stamps"]
    shown = dark(tmp_path / "maps")
    spots, sizes = centres(shown)
    assert len(spots) == told["placed"] and sizes.min() > 100
    assert not shown[:, SIDE // 2 :].any() and spots[:, 0].max() > SIDE // 2 - 22


def ramps() -> npt.NDArray[np.float64]:
    """A tile that repeats and is unlike on every side."""
    y, x = np.mgrid[0:128, 0:128] / 128 * 2 * np.pi
    waves = np.sin(x + 0.5) + 0.6 * np.cos(2 * y + x) + 0.3 * np.sin(3 * y)
    return np.asarray((waves - waves.min()) / np.ptp(waves))


def test_a_cloth_goes_on_over_a_cut_of_the_uv(painter: Path, tmp_path: Path, grey: Json) -> None:
    """The plane in one piece, mirrored on its sheet, and cut into two islands, one of them turned
    by 90 degrees."""
    height(tmp_path / "masks" / "cloth.png", ramps())
    own = {"alpha": "./cloth.png", "width_mm": 50, "heights_mm": [-0.5, 0.5], "up": [0, 0, -1]}
    grey["stamps"] = {"Cloth": {**own, "repeat": {}}}
    grey["regions"][0]["layers"].append(ink("Cloth"))
    whole: list[Quad] = [(flat(-10, 10), (0.125, 0.125, 0.875, 0.875))]
    mirrored: list[Quad] = [(flat(-10, 10), (0.875, 0.125, 0.125, 0.875))]
    left = flat(-10, 0)
    cut: list[Quad] = [
        (left[1:] + left[:1], (0.0625, 0.0625, 0.8125, 0.4375)),
        (flat(0, 10), (0.0625, 0.5, 0.25, 0.875)),
    ]
    shades = {}
    for name, quads in (("whole", whole), ("mirrored", mirrored), ("cut", cut)):
        write_mesh(tmp_path / "plane.obj", quads)
        (tmp_path / "plane.uzp").unlink(missing_ok=True)
        [told] = painted(painter, tmp_path, grey, "--maps", str(tmp_path / name))["stamps"]
        assert told["parts"] == 1 and told["stretch"] == pytest.approx(1, abs=0.002)
        assert told["seams_cm"] == 0
        shades[name] = codes(tmp_path / name, "BaseColor")[..., 1]
    one, two = shades["whole"], shades["cut"]
    # The left half of the plane, in the cut sheet turned a quarter.
    there = two[144:240, 16:208]
    assert np.ptp(one[32:224, 32:128]) > 80
    back = shades["mirrored"][:, ::-1]
    assert np.abs(back[36:220, 36:220] - one[36:220, 36:220]).mean() < 2
    turned = [np.rot90(there, quarter) for quarter in range(4)]
    close = [
        np.abs(each[4:-4, 4:-4] - one[32:224, 32:128][4:-4, 4:-4]).mean()
        for each in turned
        if each.shape == (192, 96)
    ]
    assert min(close) < 2, close


def test_a_cloth_repeats_by_its_true_size_round_a_tube(
    painter: Path, tmp_path: Path, grey: Json
) -> None:
    """A sleeve 10 cm round: a tile of 20 mm shows five times round it, and is cut once along it."""
    write_mesh(tmp_path / "plane.obj", tube(10 / (2 * math.pi), 64, close=True))
    stripe = np.tile(np.arange(64) < 32, (64, 1)).astype(np.float64)
    height(tmp_path / "masks" / "stripe.png", stripe)
    own = {"alpha": "./stripe.png", "width_mm": 20, "heights_mm": [0, 1], "up": [0, 0, -1]}
    grey["stamps"] = {"Stripes": {**own, "repeat": {}}}
    grey["regions"][0]["layers"].append(ink("Stripes"))
    [told] = painted(painter, tmp_path, grey, "--maps", str(tmp_path / "maps"))["stamps"]
    assert told["seams_cm"] == pytest.approx(20, rel=0.02)
    row = dark(tmp_path / "maps")[SIDE // 2]
    starts = np.nonzero(row & ~np.roll(row, 1))[0]
    steps = np.diff(starts)
    assert 5 <= len(starts) <= 6 and np.median(steps) == pytest.approx(SIDE / 5, abs=1.1)
    assert row.mean() == pytest.approx(0.5, abs=0.03)


def crumpled(cells: int, deep: float) -> list[Quad]:
    """The plane of 20 cm with every inner corner off it by up to `deep` cm, as the folds of a low
    mesh are, and a sheet that knows nothing of it."""
    rng = np.random.default_rng(5)
    high = np.zeros((cells + 1, cells + 1))
    high[1:-1, 1:-1] = rng.uniform(-deep, deep, (cells - 1, cells - 1))
    step = 20 / cells

    def corner(i: int, j: int) -> tuple[float, float, float]:
        return (-10 + step * i, round(float(high[j, i]), 6), 10 - step * j)

    quads: list[Quad] = []
    for j in range(cells):
        for i in range(cells):
            corners = [corner(i, j), corner(i + 1, j), corner(i + 1, j + 1), corner(i, j + 1)]
            quads.append((corners, (i / cells, j / cells, (i + 1) / cells, (j + 1) / cells)))
    return quads


def test_threads_run_evenly_over_a_crumpled_mesh(painter: Path, tmp_path: Path, grey: Json) -> None:
    """`even_cm`: what the triangles bend a thread by becomes less, and the size stays."""
    write_mesh(tmp_path / "plane.obj", crumpled(16, 0.35))
    stripe = np.tile(np.arange(64)[:, None] < 32, (1, 64)).astype(np.float64)
    height(tmp_path / "masks" / "stripe.png", stripe)
    own = {"alpha": "./stripe.png", "width_mm": 20, "heights_mm": [0, 1], "up": [0, 0, -1]}
    grey["regions"][0]["layers"].append(ink("Stripes"))
    told, waves, shares = {}, {}, {}
    for even in (0, 8):
        grey["stamps"] = {"Stripes": {**own, "repeat": {"even_cm": even}}}
        (tmp_path / "plane.uzp").unlink(missing_ok=True)
        maps = tmp_path / str(even)
        [told[even]] = painted(painter, tmp_path, grey, "--maps", str(maps))["stamps"]
        shown = dark(maps)
        shares[even] = shown.mean()
        # How far the upper edge of the stripe nearest to the middle strays from a straight line.
        edge = np.array(
            [np.nonzero(np.diff(column.astype(int)) == 1)[0] for column in shown.T[16:-16]], object
        )
        line = np.array([each[np.argmin(np.abs(each - SIDE / 2))] for each in edge], np.float64)
        at = np.arange(len(line))
        waves[even] = np.std(line - np.polyval(np.polyfit(at, line, 1), at))
    assert told[8]["seams_cm"] == 0
    assert waves[8] < 0.75 * waves[0], waves
    assert told[8]["stretch"] < 1.3 and abs(shares[8] - 0.5) < 0.05


def test_scattered_ones_keep_their_distance(painter: Path, tmp_path: Path, dots: Json) -> None:
    del dots["stamps"]["Dots"]["repeat"]
    dots["stamps"]["Dots"]["scatter"] = {"apart_mm": 20, "seed": 2}
    [told] = painted(painter, tmp_path, dots, "--maps", str(tmp_path / "maps"))["stamps"]
    spots, sizes = centres(dark(tmp_path / "maps"))
    apart = np.linalg.norm(spots[:, None] - spots[None], axis=2)[np.triu_indices(len(spots), 1)]
    inside = np.abs(spots - SIDE / 2).max(1) < SIDE / 2 - 8
    assert len(spots) == told["placed"] and apart.min() > 0.93 * 20 * 1.28
    # Discs at random fill about half of a plane: no hole where one more would fit twice over.
    assert 60 <= len(spots) <= 90 and sizes[inside].min() > 110


def test_several_alphas_share_the_places(painter: Path, tmp_path: Path, dots: Json) -> None:
    height(tmp_path / "masks" / "small.png", np.ones((8, 8)))
    about = {"width_mm": 4, "length_mm": 4, "low_mm": 0, "high_mm": 1, "tiles": "no"}
    for name, wide in (("Small", 4), ("Large", 12)):
        folder = tmp_path / "alphas" / name
        height(folder / "height.png", np.ones((16, 16)))
        text = json.dumps({**about, "width_mm": wide, "length_mm": wide})
        (folder / "alpha.json").write_text(text, encoding="utf-8")
    dots["alphas"] = "alphas"
    many = {"step_mm": [16, 16], "whole": True}
    dots["stamps"]["Dots"] = {"alpha": {"Small": 3, "Large": 1}, "repeat": many}
    [told] = painted(painter, tmp_path, dots, "--maps", str(tmp_path / "maps"))["stamps"]
    _, sizes = centres(dark(tmp_path / "maps"))
    assert set(told["sha256"]) == {"Small", "Large"} and len(sizes) == told["placed"]
    assert 0.1 < (sizes > 100).mean() < 0.4


@pytest.mark.parametrize(("rule", "over"), [("higher", 1.0), ("sum", 1.5), ("later", 0.5)])
def test_where_two_overlap(
    painter: Path, tmp_path: Path, dots: Json, rule: str, over: float
) -> None:
    """Steps, low on their left: each lies with its low half on the high half of the one before."""
    wedge = np.tile(np.r_[np.full(32, 0.5), np.ones(32)], (64, 1))
    height(tmp_path / "masks" / "wedge.png", wedge)
    dots["stamps"]["Dots"] = plates(
        alpha="./wedge.png",
        width_mm=40,
        length_mm=20,
        repeat={"step_mm": [20, 20], "overlap": rule},
    )
    layers = dots["regions"][0]["layers"]
    layers[1:] = [ink("Dots", mm=[0, 2])]
    painted(painter, tmp_path, dots, "--maps", str(tmp_path / "maps"))
    shade = codes(tmp_path / "maps", "BaseColor")[SIDE // 2 - 6 : SIDE // 2 + 6, 60:196, 1]
    layers[1:] = [{"type": "fill", "label": "Same", "color": [20] * 3, "op": over / 2}]
    (tmp_path / "plane.uzp").unlink()
    painted(painter, tmp_path, dots, "--maps", str(tmp_path / "same"))
    wanted = codes(tmp_path / "same", "BaseColor")[0, 0, 1]
    assert np.median(np.abs(shade - wanted)) <= 1, (np.median(shade), wanted)


def test_every_cloth_of_the_library_is_laid(painter: Path, tmp_path: Path, grey: Json) -> None:
    """The library beside the program, by name and at its own size; its tiles join."""
    cloths = sorted(each.parent for each in ALPHAS.glob("Cloth/*/alpha.json"))
    assert cloths
    for folder in cloths:
        about = json.loads((folder / "alpha.json").read_text(encoding="utf-8"))
        assert about["name"] == folder.name and about["tiles"] == "both"
        read = cv2.imread(str(folder / "height.png"), cv2.IMREAD_UNCHANGED)
        assert read is not None
        picture = read.astype(np.float64)
        for axis in (0, 1):
            steps = np.abs(np.diff(picture, axis=axis)).mean(1 - axis)
            joint = np.abs(np.take(picture, 0, axis) - np.take(picture, -1, axis)).mean()
            assert joint < 1.3 * steps.max(), folder.name
    names = [folder.name for folder in cloths]
    grey["stamps"] = {name: {"alpha": name, "repeat": {}, "up": [0, 0, -1]} for name in names}
    layers = grey["regions"][0]["layers"]
    layers += [{"type": "relief", "label": name, "stamp": name, "op": 0.1} for name in names]
    report = painted(painter, tmp_path, grey)
    assert {told["stamp"] for told in report["stamps"]} == set(names)
    assert all(told["texels"] > SIDE**2 - 9 for told in report["stamps"])


def test_what_cannot_be_repeated_is_said(painter: Path, tmp_path: Path, dots: Json) -> None:
    folder = tmp_path / "alphas" / "Rivet"
    height(folder / "height.png", np.ones((16, 16)))
    about = {"width_mm": 4, "length_mm": 4, "low_mm": 0, "high_mm": 1, "tiles": "no"}
    (folder / "alpha.json").write_text(json.dumps(about), encoding="utf-8")
    dots["alphas"] = "alphas"
    rivet = {"alpha": "Rivet"}
    wrong: list[tuple[Json, str]] = [
        (plates(), "needs one of 'at'"),
        (plates(at=[0, 0, 0], repeat={}), "needs one of 'at'"),
        ({**rivet, "repeat": {}}, "does not go on over its own edges"),
        ({**rivet, "repeat": {"step_mm": [0, 4]}}, "two lengths above 0"),
        ({**rivet, "repeat": {"step_mm": [0.1, 0.1]}}, "'step' is so small"),
        (plates(repeat={"shift": 0.5}), "without 'step_mm'"),
        (plates(repeat={"step_mm": [9, 9]}, both=True), "'both' is for a stamp at a point"),
        ({**rivet, "scatter": {}}, "apart_mm"),
        ({**rivet, "scatter": {"apart_mm": 0.05}}, "'apart' is too small"),
        ({**rivet, "scatter": {"apart_mm": 9, "vary": {"place_mm": 1}}}, "'place_mm'"),
        ({"alpha": {"Rivet": 0}, "repeat": {"step_mm": [9, 9]}}, "a share above 0"),
        ({"alpha": {"Rivet": 1, "None": 1}, "scatter": {"apart_mm": 9}}, "no alpha 'None'"),
    ]
    for given, told in wrong:
        dots["stamps"]["Dots"] = given
        run = paint(painter, tmp_path, dots)
        assert run.returncode != 0 and told in run.stderr, (told, run.stderr)
        assert not (tmp_path / "plane.uzp").exists()
