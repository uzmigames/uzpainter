"""`UzPainter.exe look`, the pictures of a painted model (`src/preview/PREVIEW.md`, "Looks").

The meshes are closed forms written as OBJ text in the program's world: Y up, the front at +Z, and a
unit that is a metre because the file states none. A table of views has Z up and the front at -Y, so
the point (x, y, z) of the mesh is (x, -z, y) in it.
"""

from __future__ import annotations

import json
import math
import subprocess
from collections.abc import Sequence
from pathlib import Path
from typing import Any

import numpy as np
import numpy.typing as npt
import pytest

from tests.preview.conftest import NO_GPU
from tools.parity.feasibility import png

pytestmark = pytest.mark.skipif(NO_GPU, reason="UZP_NO_GPU=1: a look is drawn on the graphics card")

Image = npt.NDArray[np.integer[Any]]
WIDTH, HEIGHT = 128, 92
GREY = 89  # the backdrop without a light of its own: linear 0.1
IDENTITY = [[1, 0, 0], [0, 1, 0], [0, 0, 1]]


class Quads:
    """An OBJ of rectangles, each `right` x `up` round its centre, with its own box of the UVs."""

    def __init__(self) -> None:
        self.lines: list[str] = []
        self.count = 0

    def add(
        self,
        centre: Sequence[float],
        right: Sequence[float],
        up: Sequence[float],
        box: tuple[float, float, float, float] = (0, 0, 1, 1),
    ) -> Quads:
        c, r, u = (np.asarray(v, float) for v in (centre, right, up))
        for a, b in ((-0.5, -0.5), (0.5, -0.5), (0.5, 0.5), (-0.5, 0.5)):
            self.lines.append("v " + " ".join(f"{v!r}" for v in (c + a * r + b * u).tolist()))
            s, t = box[0] + (a + 0.5) * (box[2] - box[0]), box[1] + (b + 0.5) * (box[3] - box[1])
            self.lines.append(f"vt {s!r} {t!r}")
        i = self.count
        self.lines += [f"f {i + 1}/{i + 1} {i + 2}/{i + 2} {i + 3}/{i + 3}"]
        self.lines += [f"f {i + 1}/{i + 1} {i + 3}/{i + 3} {i + 4}/{i + 4}"]
        self.count += 4
        return self

    def write(self, path: Path) -> Path:
        path.write_text("\n".join(self.lines) + "\n", encoding="utf-8")
        return path


def sphere(path: Path, rings: int = 24, sides: int = 48) -> Path:
    """A sphere of radius 1, turned onto itself by a quarter."""
    lines, faces = [], []
    for i in range(rings + 1):
        for j in range(sides + 1):
            down, turn = math.pi * i / rings, 2 * math.pi * (j % sides) / sides
            x, z = math.sin(down) * math.sin(turn), math.sin(down) * math.cos(turn)
            lines += [f"v {x!r} {math.cos(down)!r} {z!r}", f"vn {x!r} {math.cos(down)!r} {z!r}"]
            lines.append(f"vt {j / sides!r} {1 - i / rings!r}")
    for i in range(rings):
        for j in range(sides):
            a = i * (sides + 1) + j + 1
            b = a + sides + 1
            for t in ((a, b, b + 1), (a, b + 1, a + 1)):
                faces.append("f " + " ".join(f"{k}/{k}/{k}" for k in t))
    path.write_text("\n".join(lines + faces) + "\n", encoding="utf-8")
    return path


def solid(colour: Sequence[int], size: int = 16) -> Image:
    return np.broadcast_to(np.asarray(colour, np.uint8), (size, size, len(colour))).copy()


def maps(folder: Path, **images: Image) -> Path:
    folder.mkdir()
    for name, image in images.items():
        png.write(folder / f"T_{name}.png", image, 8)
    return folder


def light(
    folder: Path,
    radiance: npt.NDArray[np.float64],
    strength: float = 1.0,
    camera: bool = False,
    gradient: list[Any] | None = None,
) -> Path:
    """A render standard over an environment image, as Blender would be given it."""
    rgbe = np.zeros((*radiance.shape[:2], 4), np.uint8)
    top = radiance.max(axis=2)
    lit = top > 0
    exponent = np.zeros(top.shape, int)
    exponent[lit] = np.floor(np.log2(top[lit])).astype(int) + 1
    rgbe[..., :3] = np.round(radiance * 256 / np.exp2(exponent)[..., None]).clip(0, 255)
    rgbe[..., 3] = np.where(lit, exponent + 128, 0)
    header = f"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y {top.shape[0]} +X {top.shape[1]}\n"
    (folder / "sky.hdr").write_bytes(header.encode() + rgbe.tobytes())
    background: dict[str, Any] = {"color_linear": [0.0, 0.0, 0.0, 1]}
    if gradient is not None:
        background = {"screen_gradient_srgb8": gradient}
    environment = {
        "path": "sky.hdr",
        "strength": strength,
        "camera_relative": camera,
        "camera_frame_matrix_3x3": [[1, 0, 0], [0, 0, 1], [0, 1, 0]],
        "vector_matrix_3x3": [[1, 0, 0], [0, 1, 0], [0, 0, -1]],
    }
    colours = {"view_transform": "Standard", "look": "None", "exposure_ev": 0.0, "gamma": 1.0}
    block = {"environment": environment, "color_management": colours, "background": background}
    path = folder / "standard.json"
    path.write_text(json.dumps({"presets": {"board": {"blender": block}}}), encoding="utf-8")
    return path


def run(painter: Path, *args: object) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [str(painter), "look", *map(str, args)],
        capture_output=True,
        text=True,
        encoding="utf-8",
        timeout=300,
        check=False,
    )


def look(painter: Path, mesh: Path, folder: Path, out: Path, *args: object) -> dict[str, Any]:
    done = run(painter, mesh, "--maps", folder, "--out", out, "--size", WIDTH, *args)
    assert done.returncode == 0, done.stderr
    report: dict[str, Any] = json.loads(done.stdout)
    assert report == json.loads((out / "look-report.json").read_text(encoding="utf-8"))
    return report


def picture(out: Path, name: str) -> npt.NDArray[np.int64]:
    return png.read(out / f"{name}.png").astype(np.int64)


def views(folder: Path, table: dict[str, Any]) -> Path:
    path = folder / "views.json"
    path.write_text(json.dumps(table), encoding="utf-8")
    return path


FRONT = {"front": [0, 0, None, None]}


def test_the_base_colour_picture_is_the_map(painter: Path, tmp_path: Path) -> None:
    rng = np.random.default_rng(4)
    blocks = rng.integers(0, 256, (8, 8, 3), np.uint8)
    folder = maps(tmp_path / "maps", BaseColor=blocks.repeat(16, 0).repeat(16, 1))
    mesh = Quads().add((0, 0, 0), (1.28, 0, 0), (0, 1.28, 0)).write(tmp_path / "wall.obj")
    table = views(tmp_path, {"wall": [0, 0, [0, 0, 0], 1.28]})
    report = look(painter, mesh, folder, tmp_path / "out", "--views", table)
    assert report["size"] == [WIDTH, HEIGHT]
    assert report["views"][0]["view"] == [0, 0, [0, 0, 0], 1.28]
    assert report["views"][0]["covered"] == 1
    base = picture(tmp_path / "out", "wall-basecolor")
    assert base.shape == (HEIGHT, WIDTH, 3)
    # The picture shows rows 18 to 110 of the map; the middle of a block has one colour.
    whole = blocks.repeat(16, 0).repeat(16, 1)[18:110]
    inside = np.zeros(128, bool)
    for i in range(8):
        inside[i * 16 + 3 : i * 16 + 13] = True
    where = np.ix_(inside[18:110], inside)
    np.testing.assert_array_equal(base[where], whole[where])
    # The sheet of one view is that view.
    np.testing.assert_array_equal(picture(tmp_path / "out", "look-basecolor"), base)


def test_a_mirror_shows_the_light_times_its_strength(painter: Path, tmp_path: Path) -> None:
    folder = maps(tmp_path / "maps", BaseColor=solid((255, 255, 255)), ORM=solid((255, 0, 255)))
    mesh = Quads().add((0, 0, 0), (1, 0, 0), (0, 1, 0)).write(tmp_path / "wall.obj")
    standard = light(tmp_path, np.full((32, 64, 3), 0.125), strength=2.0)
    table = views(tmp_path, {"wall": [0, 0, [0, 0, 0], 0.5]})
    options = ("--views", table, "--light", standard, "--preset", "board")
    report = look(painter, mesh, folder, tmp_path / "out", *options)
    assert report["light"]["preset"] == "board"
    # Linear 0.25 is the code 137.
    np.testing.assert_allclose(picture(tmp_path / "out", "wall"), 137, atol=1)


def test_what_glows_is_added_in_the_dark(painter: Path, tmp_path: Path) -> None:
    folder = maps(
        tmp_path / "maps",
        BaseColor=solid((200, 200, 200)),
        Emissive=solid((10, 120, 230)),
        Normal=solid((128, 128, 255)),
    )
    mesh = Quads().add((0, 0, 0), (1, 0, 0), (0, 0.5, 0)).write(tmp_path / "wall.obj")
    gradient = [[0.0, [20, 30, 40]], [1.0, [20, 30, 40]]]
    standard = light(tmp_path, np.zeros((32, 64, 3)), gradient=gradient)
    options = ("--views", views(tmp_path, FRONT), "--light", standard, "--preset", "board")
    report = look(painter, mesh, folder, tmp_path / "out", *options)
    seen = picture(tmp_path / "out", "front")
    np.testing.assert_allclose(seen[HEIGHT // 2, WIDTH // 2], (10, 120, 230), atol=1)
    np.testing.assert_array_equal(seen[0, 0], (20, 30, 40))
    # Without a centre the view frames the outline, a twentieth wider than it.
    covered = report["views"][0]["covered"]
    assert covered == pytest.approx(0.5 / 1.05**2 / (HEIGHT / WIDTH), abs=0.02)
    columns = np.flatnonzero((seen[HEIGHT // 2] != (20, 30, 40)).any(axis=1))
    np.testing.assert_allclose((columns[0], WIDTH - 1 - columns[-1]), WIDTH * 0.05 / 2.1, atol=1)
    assert report["materials"][0]["maps"] == ["base_color", "normal", "emissive"]


def test_the_light_of_the_standard_follows_the_camera(painter: Path, tmp_path: Path) -> None:
    folder = maps(tmp_path / "maps", BaseColor=solid((180, 180, 180)), ORM=solid((255, 200, 0)))
    mesh = sphere(tmp_path / "ball.obj")
    # A lamp in the middle of the image, which that standard puts to the left of the camera.
    sky = np.full((64, 128, 3), 0.02)
    sky[26:38, 58:70] = 8.0
    turned = {f"v{a}": [a, 0, None, None] for a in (0, 90, 180)}
    for camera in (True, False):
        out = tmp_path / f"out-{camera}"
        standard = light(tmp_path, sky, camera=camera)
        options = ("--views", views(tmp_path, turned), "--light", standard, "--preset", "board")
        report = look(painter, mesh, folder, out, *options)
        assert report["light"]["camera_relative"] is camera
        front, side, back = (picture(out, name) for name in turned)
        left, right = (
            front[HEIGHT // 2, WIDTH // 2 + at].mean() for at in (-WIDTH // 5, WIDTH // 5)
        )
        if camera:
            assert left > right + 40
            for other in (side, back):
                assert np.abs(other - front).mean() < 1
        else:
            assert max(np.abs(other - front).mean() for other in (side, back)) > 5


def test_the_table_gives_places_and_the_order(painter: Path, tmp_path: Path) -> None:
    colours = {"left": (250, 10, 10), "high": (10, 250, 10), "behind": (10, 10, 250)}
    base = np.zeros((16, 48, 3), np.uint8)
    for i, colour in enumerate(colours.values()):
        base[:, i * 16 : i * 16 + 16] = colour
    folder = maps(tmp_path / "maps", BaseColor=base)
    # The model's left is +X, up is +Y and the back is seen from -Z.
    mesh = (
        Quads()
        .add((2, 0, 0), (0, 0, -0.4), (0, 0.4, 0), (0.05, 0, 0.3, 1))
        .add((0, 3, 0), (0.4, 0, 0), (0, 0.4, 0), (0.38, 0, 0.63, 1))
        .add((0.5, 0, -1), (-0.4, 0, 0), (0, 0.4, 0), (0.7, 0, 0.95, 1))
        .write(tmp_path / "three.obj")
    )
    table = views(
        tmp_path,
        {
            "left": [90, 0, [2, 0, 0], 0.2],
            "high": [0, 0, [0, 0, 3], 0.2],
            "behind": [180, 0, [0.5, 1, 0], 0.2],
            "all": [35, 40, None, 5.0],
        },
    )
    out = tmp_path / "out"
    report = look(painter, mesh, folder, out, "--views", table, "--columns", 2)
    assert [view["name"] for view in report["views"]] == ["left", "high", "behind", "all"]
    assert [view["cell"] for view in report["views"]] == [[0, 0], [0, 1], [1, 0], [1, 1]]
    assert report["views"][3]["view"][3] == 5
    sheet = picture(out, "look-basecolor")
    assert sheet.shape == (2 * HEIGHT, 2 * WIDTH, 3)
    for i, (name, colour) in enumerate(colours.items()):
        assert (picture(out, f"{name}-basecolor") == colour).all()
        assert (sheet[i // 2 * HEIGHT :, i % 2 * WIDTH :][:HEIGHT, :WIDTH] == colour).all()
    only = look(painter, mesh, folder, tmp_path / "one", "--views", table, "--only", "behind")
    assert [view["name"] for view in only["views"]] == ["behind"]
    np.testing.assert_array_equal(picture(tmp_path / "one", "behind"), picture(out, "behind"))


def test_a_concept_stands_beside_the_views(painter: Path, tmp_path: Path) -> None:
    folder = maps(tmp_path / "maps", BaseColor=solid((90, 60, 30)))
    mesh = Quads().add((0, 0, 0), (1, 0, 0), (0, 1, 0)).write(tmp_path / "wall.obj")
    png.write(tmp_path / "concept.png", np.full((400, 256, 3), (1, 2, 3), np.uint8), 8)
    out = tmp_path / "out"
    report = look(painter, mesh, folder, out, "--concept", tmp_path / "concept.png")
    names = ["three_quarter", "front", "side", "side_r", "back"]
    assert [view["name"] for view in report["views"]] == names
    sheet = picture(out, "look")
    assert sheet.shape == (200, 4 * WIDTH, 3)
    assert (sheet[:, :WIDTH] == (1, 2, 3)).all()
    np.testing.assert_array_equal(sheet[:HEIGHT, WIDTH : 2 * WIDTH], picture(out, names[0]))


def test_each_region_is_seen_close_from_where_it_shows(painter: Path, tmp_path: Path) -> None:
    ids = np.zeros((64, 64, 3), np.uint8)
    ids[:32] = (0, 0, 255)  # the walls, the upper half of the UVs
    ids[32:, :32] = (255, 0, 0)
    ids[32:, 32:] = (0, 255, 0)
    folder = maps(tmp_path / "maps", BaseColor=ids, ID=ids)
    red, green = (0.05, 0.05, 0.45, 0.45), (0.55, 0.05, 0.95, 0.45)
    quads = Quads()
    # Two walls back to back, so that nothing on the one shows from the side of the other.
    quads.add((0, 0, 1), (4, 0, 0), (0, 4, 0), (0.05, 0.55, 0.45, 0.95))
    quads.add((0, 0, -1), (-4, 0, 0), (0, 4, 0), (0.55, 0.55, 0.95, 0.95))
    # An eye in front, and a patch behind.
    quads.add((1, 1, 1.05), (0.2, 0, 0), (0, 0.1, 0), red)
    quads.add((-1, -1, -1.05), (-0.3, 0, 0), (0, 0.3, 0), green)
    mesh = quads.write(tmp_path / "walls.obj")
    out = tmp_path / "out"
    options = ("--views", views(tmp_path, FRONT), "--id", folder / "T_ID.png")
    report = look(painter, mesh, folder, out, *options)
    regions = {region["colour"]: region["views"] for region in report["regions"]}
    assert regions == {
        "#ff0000": ["region-ff0000-1"],
        "#00ff00": ["region-00ff00-1"],
        "#0000ff": [],  # as large as the model: its own views show it
    }
    close = {view["name"]: view for view in report["views"]}
    azimuth, elevation, centre, width = close["region-ff0000-1"]["view"]
    assert abs(azimuth) <= 30 and abs(elevation) <= 15
    np.testing.assert_allclose(centre, (1, -1.05, 1), atol=1e-4)
    assert 0.15 < width < 0.3
    assert abs(close["region-00ff00-1"]["view"][0]) >= 150
    assert close["region-00ff00-1"]["region"] == "#00ff00"
    for name, colour in (("region-ff0000-1", (255, 0, 0)), ("region-00ff00-1", (0, 255, 0))):
        middle = picture(out, f"{name}-basecolor")[HEIGHT // 2, WIDTH // 2]
        np.testing.assert_array_equal(middle, colour)


def test_what_a_repaint_changed_is_marked(painter: Path, tmp_path: Path) -> None:
    old = solid((100, 100, 100), 64)
    new = old.copy()
    new[8:24, 40:56] = (100, 140, 100)  # a sixteenth, up and to the right
    new[40, 8] = (102, 100, 100)  # less than anybody sees
    before, after = maps(tmp_path / "old", BaseColor=old), maps(tmp_path / "new", BaseColor=new)
    mesh = Quads().add((0, 0, 0), (1, 0, 0), (0, 1, 0)).write(tmp_path / "wall.obj")
    table = views(tmp_path, {"wall": [0, 0, [0, 0, 0], 1.6], "back": [180, 0, [0, 0, 0], 1.6]})
    out = tmp_path / "out"
    report = look(painter, mesh, after, out, "--before", before, "--views", table)
    shown = {view["name"]: view for view in report["views"]}
    assert shown["wall"]["changed"] == pytest.approx(1 / 16, rel=0.1)
    lit, marked = picture(out, "wall"), picture(out, "wall-changes")
    rows, columns = np.nonzero((lit != marked).any(axis=2))
    # A metre is 80 pixels: the wall is columns 24 to 104 and rows 6 to 86.
    np.testing.assert_allclose((columns.min(), columns.max()), (24 + 50, 24 + 69), atol=1)
    np.testing.assert_allclose((rows.min(), rows.max()), (6 + 10, 6 + 29), atol=1)
    assert (marked[6 + 20, 24 + 60, [0, 2]] > lit[6 + 20, 24 + 60, [0, 2]] + 40).all()
    old_lit = picture(out, "wall-before")
    assert old_lit[26, 84, 1] < lit[26, 84, 1]
    np.testing.assert_array_equal(old_lit[70, 40], lit[70, 40])
    sheet = picture(out, "look-changes")
    assert sheet.shape[1] == 3 * WIDTH
    np.testing.assert_array_equal(sheet[:HEIGHT, :WIDTH], old_lit)
    np.testing.assert_array_equal(sheet[:HEIGHT, 2 * WIDTH :], marked)

    same = look(painter, mesh, after, tmp_path / "same", "--before", after, "--views", table)
    assert {view["changed"] for view in same["views"]} == {0}
    assert "changes" not in same["sheets"]
    assert not (tmp_path / "same" / "look-changes.png").exists()


PROJECT = """
import sys
from substance_painter import colormanagement, layerstack, project, textureset
mesh, out = sys.argv[1:]
project.create(mesh, settings=project.Settings(default_texture_resolution=256))
stack = textureset.get_active_stack()
kinds = textureset.ChannelType
stack.add_channel(kinds.Emissive, textureset.ChannelFormat.sRGB8)
fill = layerstack.insert_fill(layerstack.InsertPosition.from_textureset_stack(stack))
fill.active_channels = {kinds.BaseColor, kinds.Emissive}
fill.set_source(kinds.BaseColor, colormanagement.Color(0.2, 0.4, 0.6))
fill.set_source(kinds.Emissive, colormanagement.Color(0.9, 0.1, 0.5))
project.save_as(out, project.ProjectSaveMode.Full)
project.close()
"""


def test_a_saved_project_needs_no_export(painter: Path, tmp_path: Path) -> None:
    mesh = Quads().add((0, 0, 0), (1, 0, 0), (0, 1, 0)).write(tmp_path / "wall.obj")
    script, saved = tmp_path / "paint.py", tmp_path / "wall.uzp"
    script.write_text(PROJECT, encoding="utf-8")
    made = subprocess.run(
        [str(painter), "run", str(script), "--", str(mesh), str(saved)],
        capture_output=True,
        text=True,
        encoding="utf-8",
        timeout=300,
        check=False,
    )
    assert made.returncode == 0, made.stdout + made.stderr
    dark = light(tmp_path, np.zeros((32, 64, 3)))
    table = views(tmp_path, {"wall": [0, 0, [0, 0, 0], 0.5]})
    before = saved.read_bytes()
    out = tmp_path / "out"
    options = ("--size", WIDTH, "--views", table, "--light", dark, "--preset", "board")
    done = run(painter, saved, "--out", out, *options)
    assert done.returncode == 0, done.stderr
    assert "emissive" in json.loads(done.stdout)["materials"][0]["maps"]
    assert np.abs(picture(out, "wall-basecolor").astype(int) - (51, 102, 153)).max() <= 1
    assert np.abs(picture(out, "wall").astype(int) - (230, 26, 128)).max() <= 1
    assert saved.read_bytes() == before


def test_refusals(painter: Path, tmp_path: Path) -> None:
    folder = maps(tmp_path / "maps", BaseColor=solid((1, 2, 3)))
    (tmp_path / "empty").mkdir()
    mesh = Quads().add((0, 0, 0), (1, 0, 0), (0, 1, 0)).write(tmp_path / "wall.obj")
    table = views(tmp_path, FRONT)
    standard = light(tmp_path, np.zeros((32, 64, 3)))
    out = tmp_path / "out"
    good = (mesh, "--maps", folder, "--out", out)
    bad_name = tmp_path / "name.json"
    bad_name.write_text('{"a/b": [0, 0, null, null]}', encoding="utf-8")
    no_width = tmp_path / "width.json"
    no_width.write_text('{"a": [0, 0, [0, 0, 0], null]}', encoding="utf-8")
    cases: list[tuple[int, str, tuple[object, ...]]] = [
        (2, "--maps is needed", (mesh, "--out", out)),
        (2, "--out is needed", (mesh, "--maps", folder)),
        (2, "a project has its own", (tmp_path / "a.uzp", "--maps", folder, "--out", out)),
        (2, "--size must be a whole number", (*good, "--size", "big")),
        (1, "the size must be from 64 to 4096", (*good, "--size", 10)),
        (1, "no PNG file", (mesh, "--maps", tmp_path / "empty", "--out", out)),
        (
            1,
            "the table has no view side; it has front",
            (*good, "--views", table, "--only", "side"),
        ),
        (1, "views are chosen from a table", (*good, "--only", "side")),
        (1, "may only have letters", (*good, "--views", bad_name)),
        (1, "a centre needs a width", (*good, "--views", no_width)),
        (1, "has no preset night", (*good, "--light", standard, "--preset", "night")),
        (1, "a preset is one of a render standard", (*good, "--preset", "board")),
        (1, "ends in ID", (*good, "--id", folder)),
        (1, "must be a PNG file", (*good, "--concept", mesh)),
    ]
    for status, message, args in cases:
        done = run(painter, *args)
        assert done.returncode == status, (message, done.stderr)
        assert message in done.stderr
    assert not out.exists()
