"""The `marks` of a paint plan (`src/python/PAINT.md`; `src/surface/marks.h`): one picture laid at a
point of the model, in millimetres. CPU only."""

from __future__ import annotations

import hashlib
import json
from pathlib import Path

import cv2
import numpy as np
import numpy.typing as npt
import pytest

from tests.supervisor.test_paint_plan import Json, codes, image, paint, painted

SIDE = 256
LIBRARY = Path(__file__).resolve().parents[2] / "assets" / "marks"
GREY = 128
Quad = tuple[list[tuple[float, float, float]], tuple[float, float, float, float]]


def write_mesh(path: Path, quads: list[Quad]) -> None:
    """Quads in centimetres, corners from the lower left counter-clockwise, each with its UV box."""
    lines = ["o Plane"]
    for corners, (left, low, right, high) in quads:
        lines += [f"v {x} {y} {z}" for x, y, z in corners]
        lines += [
            f"vt {u} {v}" for u, v in ((left, low), (right, low), (right, high), (left, high))
        ]
    lines += ["usemtl Plane"]
    for q in range(len(quads)):
        a = 4 * q + 1
        lines += [f"f {a}/{a} {a + b}/{a + b} {a + b + 1}/{a + b + 1}" for b in (1, 2)]
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def flat(left: float, right: float, y: float = 0.0) -> list[tuple[float, float, float]]:
    """A part of the 20 cm plane that faces +Y, its top towards -Z."""
    return [(left, y, 10), (right, y, 10), (right, y, -10), (left, y, -10)]


@pytest.fixture
def grey(tmp_path: Path) -> Json:
    """The plane on the whole sheet, grey, and a mark of 40 x 20 mm that darkens its left half."""
    write_mesh(tmp_path / "plane.obj", [(flat(-10, 10), (0, 0, 1, 1))])
    ids = np.zeros((SIDE, SIDE, 3), np.uint8)
    ids[..., 0] = 255
    image(tmp_path / "id.png", ids)
    image(tmp_path / "ao.png", np.full((SIDE, SIDE), 255, np.uint8))
    colour = np.full((40, 80, 4), 128, np.uint8)  # blue first
    colour[..., 2], colour[..., 3] = 128 - 80, 0
    colour[:, :40, 3] = 255
    (tmp_path / "masks").mkdir()
    assert cv2.imwrite(str(tmp_path / "masks" / "half_colour.png"), colour)
    return {
        "schema": "uzpainter/paint/1",
        "name": "Plane",
        "mesh": "plane.obj",
        "size": SIDE,
        "mesh_maps": {"ID": "id.png", "AO": "ao.png"},
        "masks": "masks",
        "regions": [
            {
                "name": "Skin",
                "id": "#FF0000",
                "layers": [{"type": "fill", "label": "Grey", "color": [GREY] * 3, "rough": 0.5}],
            }
        ],
    }


def mark(**settings: object) -> Json:
    return {
        "label": "Half",
        "mark": "./half",
        "at": [0.02, 0, 0.01],
        "up": [0, 0, -1],
        "size": 40,
        **settings,
    }


def dark(folder: Path) -> npt.NDArray[np.bool_]:
    return np.asarray(codes(folder, "BaseColor")[..., 1] < GREY - 40)


def box(shown: npt.NDArray[np.bool_]) -> list[int]:
    """The first and last column and row, as the edges between texels."""
    rows, columns = np.nonzero(shown)
    return [columns.min(), columns.max() + 1, rows.min(), rows.max() + 1]


@pytest.mark.parametrize(
    ("settings", "expected"),
    [
        # 2 cm right of the middle and 1 cm below it; a millimetre is 1.28 texels.
        ({}, [[128, 153.6, 128, 153.6]]),
        ({"flip": True}, [[153.6, 179.2, 128, 153.6]]),
        ({"turn": 90}, [[140.8, 166.4, 140.8, 166.4]]),
        ({"size": 80}, [[102.4, 153.6, 115.2, 166.4]]),
        ({"both": True}, [[128, 153.6, 128, 153.6], [102.4, 128, 128, 153.6]]),
    ],
)
def test_a_mark_lies_where_the_plan_says(
    painter: Path, tmp_path: Path, grey: Json, settings: Json, expected: list[list[float]]
) -> None:
    grey["marks"] = [mark(**settings)]
    report = painted(painter, tmp_path, grey, "--maps", str(tmp_path / "maps"))
    shown = dark(tmp_path / "maps")
    whole = np.array(expected)
    middle = [whole[:, 0].min(), whole[:, 1].max(), whole[:, 2].min(), whole[:, 3].max()]
    assert np.abs(np.subtract(box(shown), middle)).max() <= 1.5, box(shown)
    area = len(expected) * (25.6 * settings.get("size", 40) / 40) ** 2
    assert abs(shown.sum() / area - 1) < 0.1
    assert len(report["marks"]) == len(expected) and report["kept"] == []


def test_nothing_is_printed_on_the_other_side_or_on_a_part_near_by(
    painter: Path, tmp_path: Path, grey: Json
) -> None:
    """A plate 2 mm thick with one side wall, and 3 mm over it a plane that it does not touch."""
    under: list[tuple[float, float, float]] = [
        (10, -0.2, 10),
        (-10, -0.2, 10),
        (-10, -0.2, -10),
        (10, -0.2, -10),
    ]
    wall: list[tuple[float, float, float]] = [
        (10, 0, 10),
        (10, -0.2, 10),
        (10, -0.2, -10),
        (10, 0, -10),
    ]
    quads: list[Quad] = [
        (flat(-10, 10), (0, 0, 0.45, 0.45)),
        (under, (0.55, 0, 1, 0.45)),
        (wall, (0.46, 0, 0.5, 0.45)),
        (flat(-10, 10, 0.3), (0, 0.55, 0.45, 1)),
    ]
    write_mesh(tmp_path / "plane.obj", quads)
    grey["marks"] = [mark(at=[0.08, 0, 0])]
    painted(painter, tmp_path, grey, "--maps", str(tmp_path / "maps"))
    shown = dark(tmp_path / "maps")
    assert shown[SIDE // 2 + 16 :, :116].sum() > 100
    assert shown.sum() == shown[SIDE // 2 + 16 :, :116].sum()


def test_no_seam_between_two_islands(painter: Path, tmp_path: Path, grey: Json) -> None:
    """The plane in one piece and cut at x = 0 into two islands: the same texels."""
    y, x = np.mgrid[0:80, 0:80] / 40 - 1
    bump = 1000 * np.exp(-4 * (x**2 + y**2)) + 300 * x * np.exp(-4 * (x**4 + y**4))
    assert cv2.imwrite(
        str(tmp_path / "masks" / "bump_relief.png"), np.asarray(32768 + bump, np.uint16)
    )
    grey["marks"] = [mark(mark="./bump", at=[0, 0, 0], size=60, turn=20)]
    whole: list[Quad] = [(flat(-10, 10), (0.125, 0.125, 0.875, 0.875))]
    cut: list[Quad] = [
        (flat(-10, 0), (0.0625, 0.125, 0.4375, 0.875)),
        (flat(0, 10), (0.5625, 0.125, 0.9375, 0.875)),
    ]
    normals = []
    for name, quads in (("whole", whole), ("cut", cut)):
        write_mesh(tmp_path / "plane.obj", quads)
        (tmp_path / "plane.uzp").unlink(missing_ok=True)
        painted(painter, tmp_path, grey, "--maps", str(tmp_path / name))
        normals.append(codes(tmp_path / name, "Normal")[32:224])
    one, two = normals
    away = np.abs(
        np.concatenate([one[:, 32:128] - two[:, 16:112], one[:, 128:224] - two[:, 144:240]], 1)
    ).max((0, 2))
    # As steep as the picture is, in mm on mm; a step at the edge would be steeper.
    down, right = np.gradient(bump / 1000, 60 / 80)
    toward = (one - 127.5) / 127.5
    steep = np.hypot(toward[..., 0], toward[..., 1]) / toward[..., 2]
    assert steep.max() == pytest.approx(np.hypot(down, right).max(), rel=0.1)
    assert away.max() <= 1, {int(c): int(away[c]) for c in np.nonzero(away > 1)[0]}


def test_the_relief_under_a_mark_is_read_with_its_opacity(
    painter: Path, tmp_path: Path, grey: Json
) -> None:
    """A mark that keeps nothing of the skin's fine relief leaves it flat, at any opacity."""
    fine = np.zeros((SIDE, SIDE), np.uint8)
    fine[:, ::2] = 8
    image(tmp_path / "masks" / "H.png", fine)
    relief = {"type": "relief", "label": "Fine", "map": "H.png", "op": 0.5}
    grey["regions"][0]["layers"].append(relief)
    amount = np.full((40, 40, 4), 128, np.uint8)
    amount[..., 3] = 0
    assert cv2.imwrite(str(tmp_path / "masks" / "smooth_colour.png"), amount)
    image(tmp_path / "masks" / "smooth_skin.png", np.full((40, 40, 3), (128, 0, 0), np.uint8))
    grey["extent_cm"] = 5  # a texel is 0.2 mm: the mean of a millimetre holds many
    grey["marks"] = [mark(mark="./smooth", at=[0, 0, 0], size=25)]
    painted(painter, tmp_path, grey, "--maps", str(tmp_path / "maps"))
    normal = codes(tmp_path / "maps", "Normal")[..., 0] - 128
    assert np.abs(normal[8:32]).max() > 2
    assert np.abs(normal[90:166, 90:166]).max() <= 1


def test_marks_that_cannot_be_laid_are_said(painter: Path, tmp_path: Path, grey: Json) -> None:
    library: Json = {"schema": "uz/mark-library/1", "marks": {}}
    png = (tmp_path / "masks" / "half_colour.png").read_bytes()
    file = {"file": "masks/half_colour.png", "sha256": hashlib.sha256(png).hexdigest()}
    library["marks"] = {"half": {"size_mm": 40, "colour": file}}
    (tmp_path / "library.json").write_text(json.dumps(library), encoding="utf-8")
    grey["marks_library"] = "library.json"
    wrong = [
        ([mark(mark="scar")], ["no mark 'scar': the library has half"]),
        ([mark(mark="./none")], ["no picture", "none_colour.png"]),
        (
            [mark(at=[0, 0.05, 0]), mark(up=[0, 1, 0])],
            ["50.0 mm from the mesh", "'up' points along"],
        ),
    ]
    for marks, told in wrong:
        grey["marks"] = marks
        run = paint(painter, tmp_path, grey)
        assert run.returncode != 0 and all(text in run.stderr for text in told), run.stderr
        assert not (tmp_path / "plane.uzp").exists()
    named = mark(mark="half")
    del named["size"]
    grey["marks"] = [named]
    painted(painter, tmp_path, grey, "--maps", str(tmp_path / "maps"))
    assert np.abs(np.subtract(box(dark(tmp_path / "maps")), [128, 153.6, 128, 153.6])).max() <= 1.5


def test_marks_come_and_go_without_a_trace(painter: Path, tmp_path: Path, grey: Json) -> None:
    painted(painter, tmp_path, grey, "--maps", str(tmp_path / "before"))
    grey["marks"] = [mark()]
    assert painted(painter, tmp_path, grey)["layers"] == 3 - 1
    again = painted(painter, tmp_path, grey, "--only", "Skin", "--maps", str(tmp_path / "maps"))
    assert dark(tmp_path / "maps").any() and again["kept"] == []
    grey["marks"] = []
    painted(painter, tmp_path, grey, "--maps", str(tmp_path / "after"))
    for file in (tmp_path / "before").glob("*.png"):
        assert file.read_bytes() == (tmp_path / "after" / file.name).read_bytes(), file.name


def test_every_mark_of_the_library_is_laid(painter: Path, tmp_path: Path, grey: Json) -> None:
    """The library beside the program, by name and at its own size, SHA-256 checked."""
    library = json.loads((LIBRARY / "library.json").read_text(encoding="utf-8"))["marks"]
    named = {
        each[part]["file"]
        for each in library.values()
        for part in ("colour", "skin", "relief")
        if part in each
    }
    assert named == {file.name for file in LIBRARY.glob("*.png")}
    grey["marks"] = [
        {"label": name, "mark": name, "at": [0, 0, 0], "up": [0, 0, -1]} for name in library
    ]
    report = painted(painter, tmp_path, grey)
    assert len(report["marks"]) == len(library)
    assert all(laid["texels"] > 0 for laid in report["marks"]), report["marks"]
    grey["marks"] = [{**grey["marks"][0], "mark": "tattoo"}]
    run = paint(painter, tmp_path, grey)
    assert run.returncode != 0 and "no mark 'tattoo': the library has" in run.stderr
    assert all(name in run.stderr for name in library)
