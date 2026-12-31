"""`UzPainter.exe id-map`, the small patches of an ID map and their repair (`SURFACE.md` §5).

The islands are squares whose UV boxes sit on whole texels, so every area is a count of texels and
the comparison is exact. No GPU is involved.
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
from tools.images import png

SIZE = 128
HALF = SIZE // 2
TEXEL = 10 / HALF  # centimetres
SKIN, PLATE, BONE = 0, 1, 2
NAMES = ["Skin", "Plate", "Bone"]
COLOURS = np.array([(200, 80, 70), (40, 90, 160), (230, 220, 190)])
LEFT = [(0, 0, 10), (10, 0, 10), (10, 0, 0), (0, 0, 0)]
RIGHT = [(10, 0, 10), (20, 0, 10), (20, 0, 0), (10, 0, 0)]
FAR = [(50, 0, 10), (60, 0, 10), (60, 0, 0), (50, 0, 0)]
Codes = npt.NDArray[np.int64]
Run = Callable[..., dict[str, Any]]


def floor() -> Mesh:
    """10 x 10 cm squares in three quarters of the sheet: `left` (lower left) and `right` (upper
    right) meet at x = 10, `far` (lower right) touches `left` in the sheet only."""
    mesh = Mesh()
    mesh.quad("left", LEFT, (0.0, 0.0, 0.5, 0.5))
    mesh.quad("right", RIGHT, (0.5, 0.5, 1.0, 1.0))
    mesh.quad("far", FAR, (0.5, 0.0, 1.0, 0.5))
    return mesh


def left(codes: Codes) -> Codes:
    return codes[HALF:, :HALF]


def right(codes: Codes) -> Codes:
    return codes[:HALF, HALF:]


def far(codes: Codes) -> Codes:
    return codes[HALF:, HALF:]


def skin() -> Codes:
    return np.full((SIZE, SIZE), SKIN)


@pytest.fixture
def id_map(surface_exe: Path, tmp_path: Path) -> Run:
    """Runs `id-map` on the floor and a map: the report, the repaired codes and the picture."""

    def go(
        codes: Codes, *more: str, boxes: Any = None, labels: Any = None, fails: int = 0
    ) -> dict[str, Any]:
        mesh, given = floor().write(tmp_path / "floor.obj"), tmp_path / "ID.png"
        image = COLOURS[codes].copy()
        image[:HALF, :HALF] = 0  # nothing is painted where there is no island
        png.write(given, image, 8)
        layers = [
            {"id": i, "material": name, "rgb": COLOURS[i].tolist()} for i, name in enumerate(NAMES)
        ]
        (tmp_path / "legend.json").write_text(json.dumps({"layers": layers}), encoding="utf-8")
        if boxes is not None:
            (tmp_path / "boxes.json").write_text(json.dumps({"boxes": boxes}), encoding="utf-8")
            more += ("--boxes", str(tmp_path / "boxes.json"))
        if labels is not None:
            np.save(tmp_path / "labels.npy", labels)
            more += ("--labels", str(tmp_path / "labels.npy"))
        out, before = tmp_path / "out", given.read_bytes()
        files = [mesh, "--id", given, "--out", out, "--legend", tmp_path / "legend.json"]
        done = subprocess.run(
            [str(part) for part in (surface_exe, "id-map", *files, *more)],
            capture_output=True,
            text=True,
            encoding="utf-8",
            timeout=120,
            check=False,
        )
        assert done.returncode == fails, done.stdout + done.stderr
        assert given.read_bytes() == before
        if fails:
            assert not out.exists()
            return {"error": done.stderr}
        report = json.loads(done.stdout)
        assert report == json.loads((out / "id-map-report.json").read_text(encoding="utf-8"))
        got = {"report": report, "patches": png.read(out / "id-patches.png")}
        got |= {entry["colour"]: entry for entry in report["colours"]}
        assert (out / "ID.png").exists() == ("repair" in report)
        if "repair" in report:
            repaired = png.read(out / "ID.png")
            assert not repaired[:HALF, :HALF].any()
            away = np.abs(repaired[:, :, None].astype(int) - COLOURS).sum(-1)
            away[:HALF, :HALF, 0] = 0
            assert not away.min(-1).any(), "a colour that is not of the legend"
            got["codes"] = away.argmin(-1)
        return got

    return go


def test_a_patch_goes_over_a_seam_and_not_over_a_gap(id_map: Run) -> None:
    codes = skin()
    left(codes)[20:24, -4:] = PLATE  # 4 x 4 texels on either side of the seam
    right(codes)[20:24, :4] = PLATE
    left(codes)[40:44, -4:] = BONE  # beside each other in the sheet, 40 cm apart on the mesh
    far(codes)[40:44, :4] = BONE
    got = id_map(codes, "--smallest", "1.5")
    one = 16 * TEXEL**2
    plate, bone, body = got["Plate"], got["Bone"], got["Skin"]
    assert (plate["patches"], plate["small"]) == (1, 1)
    assert plate["cm2"] == pytest.approx(2 * one, abs=1e-4)
    assert plate["list"][0]["cm2"] == pytest.approx(2 * one, abs=1e-4)
    assert plate["list"][0]["round"] == "Skin" and plate["rgb"] == "#285aa0"
    # Metres, Z up, the front at -Y: x = 10 cm, and 22 texels from the edge at z = 0.
    np.testing.assert_allclose(plate["list"][0]["place"], (0.1, -22 * TEXEL / 100, 0), atol=1e-4)
    assert (bone["patches"], bone["small"]) == (2, 2)
    assert [entry["cm2"] for entry in bone["list"]] == pytest.approx([one, one], abs=1e-4)
    assert (body["patches"], body["small"]) == (2, 0)  # `left` with `right`, and `far`
    assert got["report"]["small"] == 3 and "repair" not in got["report"]
    # The picture shows the small ones as they are, the rest at a third, and a white frame.
    shown = got["patches"]
    np.testing.assert_array_equal(right(shown)[20:24, :4], np.broadcast_to(COLOURS[1], (4, 4, 3)))
    np.testing.assert_array_equal(left(shown)[5, 5], COLOURS[0] // 3)
    assert (left(shown)[19 - 3, -5] == 255).all()


def test_a_small_patch_takes_the_colour_round_it(id_map: Run) -> None:
    codes = skin()
    left(codes)[:, :32] = PLATE
    left(codes)[10:13, 10:13] = SKIN  # in the plate
    left(codes)[30:33, 31:35] = BONE  # between plate and skin, a texel in the plate
    left(codes)[50:53, 50:53] = PLATE  # in the skin
    far(codes)[8:20, 8:20] = PLATE  # large enough to stay
    wanted = codes.copy()
    left(wanted)[10:13, 10:13] = PLATE
    left(wanted)[50:53, 50:53] = SKIN
    got = id_map(codes, "--smallest", "1", "--fill", "Skin,Plate")
    np.testing.assert_array_equal(got["codes"], wanted)
    repair = got["report"]["repair"]
    assert repair["filled"] == 2 and repair["changed_texels"] == 18
    assert repair["changed_cm2"] == pytest.approx(18 * TEXEL**2, abs=1e-4)
    assert repair["cm2"]["Bone"][0] == repair["cm2"]["Bone"][1]

    left(wanted)[30:33, 31:35] = SKIN  # it touches the skin with nine texels, the plate with five
    named = id_map(codes, "--smallest", "1", "--fill", "#c85046,Plate,Bone")
    np.testing.assert_array_equal(named["codes"], wanted)


def test_small_patches_side_by_side_end_as_one_colour(id_map: Run) -> None:
    codes = np.full((SIZE, SIZE), BONE)
    left(codes)[20:23, 20:23] = SKIN
    left(codes)[20:23, 23:26] = PLATE
    got = id_map(codes, "--smallest", "1", "--fill", "Skin,Plate")
    block = left(got["codes"])[20:23, 20:26]
    assert len(np.unique(block)) == 1 and block[0, 0] != BONE
    assert (got["codes"][HALF:] == BONE).sum() == SIZE * HALF - 18
    assert got["report"]["repair"]["filled"] == 1


def test_borders_are_smoothed_inside_their_island(id_map: Run) -> None:
    codes = skin()
    left(codes)[:, 32:] = PLATE
    left(codes)[4::8, 30:32] = PLATE  # teeth two texels long, one wide
    left(codes)[40, 5] = PLATE  # a texel alone
    far(codes)[:, :] = BONE
    wanted = skin()
    left(wanted)[:, 32:] = PLATE
    far(wanted)[:, :] = BONE
    got = id_map(codes, "--smooth", str(2 * TEXEL))
    np.testing.assert_array_equal(got["codes"], wanted)
    assert got["report"]["repair"]["changed_texels"] == 8 * 2 + 1


def test_a_place_takes_the_labels_of_the_high_mesh(id_map: Run, tmp_path: Path) -> None:
    high = Mesh()
    for i in range(20):  # strips of a centimetre along x, just above the floor
        strip = [(i, 0.1, 10), (i + 1, 0.1, 10), (i + 1, 0.1, 0), (i, 0.1, 0)]
        high.quad(f"strip{i}", strip, (0.0, 0.0, 1.0, 1.0))
    labels = np.zeros(40, np.int32)
    labels[2 * 3 : 2 * 5] = PLATE  # x from 3 to 5
    labels[2 * 7 : 2 * 8] = BONE  # x from 7 to 8: not allowed in the box
    labels[2 * 15 :] = PLATE  # beyond the box
    codes = skin()
    left(codes)[:, 60:] = PLATE
    box = {"name": "belt", "box": [0, 0.09, -0.05, 0, -0.01, 0.01], "colours": ["Skin", "Plate"]}
    options = ("--high", str(high.write(tmp_path / "high.obj")))
    wrong = id_map(codes, *options, boxes=[box], labels=labels[:-1], fails=1)
    assert "39 labels and the high mesh has 40 triangles" in wrong["error"]
    got = id_map(codes, *options, boxes=[box], labels=labels)
    x, z = (np.arange(HALF) + 0.5) * TEXEL, (np.arange(HALF) + 0.5) * TEXEL
    wanted = codes.copy()
    left(wanted)[np.ix_(z < 5, (x > 3) & (x < 5))] = PLATE
    np.testing.assert_array_equal(got["codes"], wanted)
    (place,) = got["report"]["repair"]["boxes"]
    changed = int((wanted != codes).sum()) * TEXEL**2
    assert place["name"] == "belt" and place["changed_cm2"] == pytest.approx(changed, abs=1e-4)
    assert place["changed_cm2"] == round(place["changed_cm2"], 4)


def test_the_colours_are_found_without_a_legend(surface_exe: Path, tmp_path: Path) -> None:
    codes = skin()
    left(codes)[:, :32] = PLATE
    image = COLOURS[codes].copy()
    png.write(tmp_path / "ID.png", image, 8)
    mesh = floor().write(tmp_path / "floor.obj")
    files = [mesh, "--id", tmp_path / "ID.png", "--out", tmp_path / "out"]
    command = [str(part) for part in (surface_exe, "id-map", *files)]
    done = subprocess.run(command, capture_output=True, text=True, check=False)
    assert done.returncode == 0, done.stderr
    found = {entry["colour"]: entry["cm2"] for entry in json.loads(done.stdout)["colours"]}
    assert found == pytest.approx({"#285aa0": 50, "#c85046": 250}, abs=1e-3)


def test_what_it_refuses(id_map: Run, surface_exe: Path, tmp_path: Path) -> None:
    codes = skin()
    assert (
        "has no colour Horn; it has Skin, Plate, Bone"
        in (id_map(codes, "--fill", "Skin,Horn", fails=1)["error"])
    )
    assert "name two or more" in id_map(codes, "--fill", "Skin", fails=1)["error"]
    box = {"name": "a", "box": [0, 1, 0, 1, 1, 1], "colours": ["Skin", "Bone"]}
    assert "needs the boxes, the high mesh" in id_map(codes, boxes=[box], fails=1)["error"]
    high = ("--high", str(tmp_path / "floor.obj"))
    empty = id_map(codes, *high, boxes=[box], labels=np.zeros(6, np.int32), fails=1)
    assert "the box a is empty" in empty["error"]
    (tmp_path / "out").mkdir()
    given = tmp_path / "out" / "ID.png"
    given.write_bytes((tmp_path / "ID.png").read_bytes())
    files = [tmp_path / "floor.obj", "--id", given, "--smooth", "1", "--out", tmp_path / "out"]
    command = [str(part) for part in (surface_exe, "id-map", *files)]
    over = subprocess.run(command, capture_output=True, text=True, check=False)
    assert over.returncode == 1 and "only read" in over.stderr
    assert [path.name for path in (tmp_path / "out").iterdir()] == ["ID.png"]
    usage = subprocess.run([surface_exe, "id-map"], capture_output=True, text=True, check=False)
    assert usage.returncode == 2 and "usage: UzPainter.exe id-map" in usage.stderr
