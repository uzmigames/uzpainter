"""`UzPainter.exe uv unwrap` and `uv check` (`src/uv/UV.md`, decision 436).

The shapes are closed forms written as GLB at test time. What the command says of its own result is
checked here from the files it wrote: the triangles are read again and measured with numpy, and the
overlaps are counted on a grid of points, not with the command's own clipping. No GPU is involved.
"""

from __future__ import annotations

import json
import math
import shutil
import struct
import subprocess
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

import numpy as np
import pytest

from tests.mesh.mesh_fixtures import (
    FbxGeometry,
    FbxModel,
    GltfNode,
    Primitive,
    fbx_ascii,
    gltf_document,
    write_glb,
)
from tools.program import EXE

REPO_ROOT = Path(__file__).resolve().parents[2]


@pytest.fixture(scope="module")
def exe(tmp_path_factory: pytest.TempPathFactory) -> Path:
    zig = shutil.which("zig")
    if zig is None:
        pytest.skip("zig is not on PATH; the uv command cannot be built")
    prefix = tmp_path_factory.mktemp("uv")
    build = subprocess.run(
        [zig, "build", "uv-tests", "--prefix", str(prefix)],
        cwd=REPO_ROOT,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=3600,
        check=False,
    )
    assert build.returncode == 0, build.stdout + build.stderr
    return prefix / "bin" / f"uzp-uv-tests{EXE}"


# ---------------------------------------------------------------------------------------------
# Shapes: points, triangles seen from outside counter-clockwise, y up as glTF has it


@dataclass
class Shape:
    points: list[tuple[float, float, float]] = field(default_factory=list)
    triangles: list[tuple[int, int, int]] = field(default_factory=list)
    face_part: list[int] = field(default_factory=list)
    parts: list[Any] = field(default_factory=list)

    def add(self, part: Any, grid: np.ndarray, *, wrap_u: bool, wrap_v: bool, at: float) -> int:
        """A grid [v, u, 3] of quads as one part, moved by `at` along x; the first point's index."""
        rows, columns = grid.shape[:2]
        first = len(self.points)
        for p in grid.reshape(-1, 3):
            self.points.append((float(p[0]) + at, float(p[1]), float(p[2])))
        for v in range(rows if wrap_v else rows - 1):
            for u in range(columns if wrap_u else columns - 1):
                a, b = v * columns + u, v * columns + (u + 1) % columns
                c, d = (v + 1) % rows * columns + (u + 1) % columns, (v + 1) % rows * columns + u
                self.triangles += [
                    (first + a, first + b, first + c),
                    (first + a, first + c, first + d),
                ]
                self.face_part += [len(self.parts)] * 2
        self.parts.append(part)
        return first

    def cap(self, ring: list[int], tip: tuple[float, float, float]) -> None:
        """A fan from `ring` to a new point `tip`, of the last part."""
        self.points.append(tip)
        for k, a in enumerate(ring):
            self.triangles.append((a, ring[(k + 1) % len(ring)], len(self.points) - 1))
            self.face_part.append(len(self.parts) - 1)

    def parts_file(self, **options: Any) -> dict[str, Any]:
        return {
            "schema": "uzpainter/uv-parts/1",
            "parts": self.parts,
            "face_part": self.face_part,
            "sheet": 1024,
            "gap_px": 10,
            "border_px": 5,
            "limits": {"used": 0.2, "stretch_p90": 2.0, "over_2": 0.2},
            **options,
        }


def tube(radius: float, height: float, around: int = 24, along: int = 9) -> np.ndarray:
    turn = np.arange(around) * 2 * math.pi / around
    rows = np.linspace(0.0, height, along)
    # Counter-clockwise from outside: u goes against the angle when y goes up.
    x = np.stack([np.cos(-turn) * radius] * along)
    z = np.stack([np.sin(-turn) * radius] * along)
    return np.stack([x, np.repeat(rows[:, None], around, axis=1), z], axis=2)


def ball(shape: Shape, part: Any, radius: float, at: float, around: int = 24) -> None:
    tilt = np.linspace(-math.pi / 2, math.pi / 2, 13)[1:-1]
    grid = np.stack([tube(1.0, 0.0, around, 1)[0] * math.cos(t) * radius for t in tilt])
    grid[:, :, 1] = (np.sin(tilt) * radius)[:, None]
    first = shape.add(part, grid, wrap_u=True, wrap_v=False, at=at)
    top = [first + (len(tilt) - 1) * around + k for k in range(around)]
    shape.cap(top, (at, radius, 0.0))
    shape.cap([first + k for k in reversed(range(around))], (at, -radius, 0.0))


def ring(radius: float, thick: float) -> np.ndarray:
    u, v = np.meshgrid(np.arange(32) * 2 * math.pi / 32, np.arange(16) * 2 * math.pi / 16)
    out = radius + thick * np.cos(v)
    return np.stack([out * np.cos(-u), thick * np.sin(v), out * np.sin(-u)], axis=2)


def sheet(side: float, cells: int = 8) -> np.ndarray:
    line = np.linspace(-side / 2, side / 2, cells + 1)
    x, y = np.meshgrid(line, line)
    return np.stack([x, y, np.zeros_like(x)], axis=2)


def write_shape(path: Path, shape: Shape, name: str = "Low") -> Path:
    corner = np.array([shape.points[i] for t in shape.triangles for i in t])
    normals = np.zeros((len(shape.points), 3))
    t = np.array(shape.triangles)
    flat = np.cross(corner[1::3] - corner[::3], corner[2::3] - corner[::3])
    for k in range(3):
        np.add.at(normals, t[:, k], flat)
    length = np.linalg.norm(normals, axis=1, keepdims=True)
    normals /= np.where(length > 0, length, 1.0)
    primitive = Primitive(
        positions=shape.points,
        indices=[i for t in shape.triangles for i in t],
        normals=[(float(n[0]), float(n[1]), float(n[2])) for n in normals],
        material=0,
    )
    document, blob = gltf_document([[primitive]], [GltfNode(name=name, mesh=0)], ["Body"], [0])
    return write_glb(path, document, blob)


def solids() -> Shape:
    shape = Shape()
    ball(shape, "ball", 0.10, 0.0)
    shape.add("tube", tube(0.05, 0.3), wrap_u=True, wrap_v=False, at=0.3)
    cone = tube(0.06, 0.2)
    cone[:, :, [0, 2]] *= np.linspace(1.0, 0.1, len(cone))[:, None, None]
    first = shape.add("claw", cone, wrap_u=True, wrap_v=False, at=0.6)
    shape.cap([first + 8 * 24 + k for k in range(24)], (0.6, 0.22, 0.0))
    shape.add("ring", ring(0.10, 0.03), wrap_u=True, wrap_v=True, at=0.9)
    shape.add({"name": "plate", "density": 2.0}, sheet(0.1), wrap_u=False, wrap_v=False, at=1.2)
    return shape


# ---------------------------------------------------------------------------------------------
# Running the command and reading what it wrote


def run(exe: Path, *args: str | Path) -> tuple[int, dict[str, Any], str]:
    done = subprocess.run(
        [str(exe), "uv", *map(str, args)],
        capture_output=True,
        text=True,
        encoding="utf-8",
        timeout=300,
        check=False,
    )
    return done.returncode, json.loads(done.stdout) if done.stdout else {}, done.stderr


def unwrap(
    exe: Path, mesh: Path, parts: dict[str, Any], out: Path
) -> tuple[int, dict[str, Any], str]:
    listed = mesh.with_suffix(".parts.json")
    listed.write_text(json.dumps(parts), encoding="utf-8")
    return run(exe, "unwrap", mesh, "--parts", listed, "--out", out)


def read_glb(path: Path) -> tuple[dict[str, Any], np.ndarray, np.ndarray]:
    """The document, and per triangle its corners' positions and UVs (v up)."""
    data = path.read_bytes()
    length = struct.unpack_from("<I", data, 12)[0]
    document = json.loads(data[20 : 20 + length])
    blob = data[28 + length :]

    def values(index: int) -> np.ndarray:
        accessor = document["accessors"][index]
        view = document["bufferViews"][accessor["bufferView"]]
        kind = np.uint32 if accessor["componentType"] == 5125 else np.float32
        width = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}[accessor["type"]]
        flat = np.frombuffer(blob, kind, accessor["count"] * width, view["byteOffset"])
        return flat.reshape(-1, width)

    points, uvs = [], []
    for mesh in document["meshes"]:
        for primitive in mesh["primitives"]:
            index = values(primitive["indices"])[:, 0]
            points.append(values(primitive["attributes"]["POSITION"])[index])
            uvs.append(values(primitive["attributes"]["TEXCOORD_0"])[index])
    uv = np.concatenate(uvs).reshape(-1, 3, 2).astype(np.float64)
    uv[:, :, 1] = 1.0 - uv[:, :, 1]
    return document, np.concatenate(points).reshape(-1, 3, 3), uv


def double_covered(uv: np.ndarray, grid: int = 701) -> int:
    """Points of a grid that lie well inside two triangles or more."""
    count = np.zeros((grid, grid), np.int32)
    for t in uv * grid:
        low = np.maximum(np.floor(t.min(0)).astype(int), 0)
        high = np.minimum(np.ceil(t.max(0)).astype(int), grid - 1)
        x, y = np.meshgrid(np.arange(low[0], high[0] + 1), np.arange(low[1], high[1] + 1))
        inside = np.ones(x.shape, bool)
        for k in range(3):
            a, b = t[k], t[(k + 1) % 3]
            inside &= (b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0]) > 1e-6
        count[y[inside], x[inside]] += 1
    return int((count > 1).sum())


def signed_area(uv: np.ndarray) -> np.ndarray:
    a, b = uv[:, 1] - uv[:, 0], uv[:, 2] - uv[:, 0]
    area: np.ndarray = (a[:, 0] * b[:, 1] - a[:, 1] * b[:, 0]) / 2
    return area


def solid_area(points: np.ndarray) -> np.ndarray:
    corner = points.astype(np.float64)
    turned = np.cross(corner[:, 1] - corner[:, 0], corner[:, 2] - corner[:, 0])
    area: np.ndarray = np.linalg.norm(turned, axis=1) / 2
    return area


# ---------------------------------------------------------------------------------------------


def test_every_kind_of_part_becomes_one_island(exe: Path, tmp_path: Path) -> None:
    shape = solids()
    low = write_shape(tmp_path / "low.glb", shape)
    code, report, errors = unwrap(exe, low, shape.parts_file(), tmp_path / "out")
    assert code == 0, errors
    assert report["passed"] and report["saved"]
    assert report["sheet"]["islands"] == 5
    assert sorted(p.name for p in (tmp_path / "out").iterdir()) == [
        "low.fbx",
        "low.glb",
        "uv-layout.png",
        "uv-report.json",
    ]
    assert json.loads((tmp_path / "out" / "uv-report.json").read_text("utf-8")) == report

    document, points, uv = read_glb(tmp_path / "out" / "low.glb")
    assert [n["name"] for n in document["nodes"]] == ["Low"]
    assert [m["name"] for m in document["materials"]] == ["Body"]
    wanted = np.array(shape.points, np.float32)[np.array(shape.triangles)]
    np.testing.assert_array_equal(points, wanted)
    flat, part = signed_area(uv), np.array(shape.face_part)
    assert (flat > 0).all()
    assert double_covered(uv) == 0
    assert uv.min() * 1024 >= 5 - 1e-3 and (1 - uv.max()) * 1024 >= 5 - 1e-3
    # One density for all, times the factor of the part.
    solid = solid_area(points)
    density = np.array(
        [math.sqrt(flat[part == p].sum() / solid[part == p].sum()) for p in range(5)]
    )
    np.testing.assert_allclose(density / density[0], [1, 1, 1, 1, 2], rtol=1e-4)
    # The gap, between the corners of different islands (their edges are shorter than it is wide).
    corners = [uv[part == p].reshape(-1, 2) for p in range(5)]
    for p in range(5):
        for q in range(p):
            apart = np.linalg.norm(corners[p][:, None] - corners[q][None], axis=2).min()
            assert apart * 1024 >= 10 - 1e-3


def test_an_island_stands_upright(exe: Path, tmp_path: Path) -> None:
    shape = Shape()
    shape.add("tube", tube(0.05, 0.4), wrap_u=True, wrap_v=False, at=0.0)
    lying = {"name": "lying", "up": [0, -1, 0]}
    shape.add(lying, tube(0.05, 0.4), wrap_u=True, wrap_v=False, at=0.3)
    low = write_shape(tmp_path / "low.glb", shape)
    code, _, errors = unwrap(exe, low, shape.parts_file(), tmp_path / "out")
    assert code == 0, errors
    _, points, uv = read_glb(tmp_path / "out" / "low.glb")
    part = np.array(shape.face_part)
    for p, sign in ((0, 1.0), (1, -1.0)):
        height, v = points[part == p][:, :, 1].ravel(), uv[part == p][:, :, 1].ravel()
        slope, _ = np.polyfit(height, v, 1)
        assert slope * sign > 0
        assert abs(np.corrcoef(height, v)[0, 1]) > 0.999


def seam_columns(shape: Shape, uv: np.ndarray, around: int) -> set[int]:
    """The columns of a tube along which every point has two UVs."""
    places: dict[int, set[tuple[float, float]]] = {}
    for t, corners in zip(shape.triangles, uv, strict=True):
        for i, p in zip(t, corners, strict=True):
            places.setdefault(i, set()).add((round(float(p[0]), 5), round(float(p[1]), 5)))
    rows = len(shape.points) // around
    return {u for u in range(around) if all(len(places[r * around + u]) == 2 for r in range(rows))}


def test_listed_edges_are_and_are_not_seams(exe: Path, tmp_path: Path) -> None:
    around, along = 12, 6
    shape = Shape()
    shape.add("tube", tube(0.05, 0.2, around, along), wrap_u=True, wrap_v=False, at=0.0)
    low = write_shape(tmp_path / "low.glb", shape)

    def column(u: int) -> list[list[int]]:
        return [[r * around + u, (r + 1) * around + u] for r in range(along - 1)]

    code, _, errors = unwrap(exe, low, shape.parts_file(seams=column(7)), tmp_path / "must")
    assert code == 0, errors
    assert seam_columns(shape, read_glb(tmp_path / "must" / "low.glb")[2], around) == {7}

    across = [
        [r * around + u, (r + 1) * around + (u + 1) % around]
        for u in range(around)
        for r in range(along - 1)
    ]
    others = [edge for u in range(around) if u != 3 for edge in column(u)]
    parts = shape.parts_file(not_seams=across + others)
    code, _, errors = unwrap(exe, low, parts, tmp_path / "must-not")
    assert code == 0, errors
    assert seam_columns(shape, read_glb(tmp_path / "must-not" / "low.glb")[2], around) == {3}

    code, _, errors = unwrap(
        exe, low, shape.parts_file(not_seams=across + others + column(3)), tmp_path / "no"
    )
    assert code == 1
    assert "part 'tube'" in errors and "not_seams" in errors
    code, _, errors = unwrap(exe, low, shape.parts_file(seams=[[0, 30]]), tmp_path / "no")
    assert code == 1 and "0-30 is not an edge" in errors
    assert not (tmp_path / "no").exists()


def test_the_split_vertices_of_gltf_are_one_point(exe: Path, tmp_path: Path) -> None:
    """A box with a vertex per face corner, as glTF stores hard edges, is one closed part."""
    shape = Shape(parts=["box"])
    for axis in range(3):
        for side in (-1.0, 1.0):
            u, v = np.roll(np.eye(3), axis + 1, axis=0)[0], np.roll(np.eye(3), axis + 1, axis=0)[1]
            n = np.cross(u, v)
            if side < 0:
                u, v = v, u
            first = len(shape.points)
            for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                p = (n * side + u * a + v * b) * 0.1
                shape.points.append((float(p[0]), float(p[1]), float(p[2])))
            shape.triangles += [(first, first + 1, first + 2), (first, first + 2, first + 3)]
            shape.face_part += [0, 0]
    low = write_shape(tmp_path / "low.glb", shape)
    code, report, errors = unwrap(exe, low, shape.parts_file(), tmp_path / "out")
    assert code == 0, errors
    assert report["sheet"]["islands"] == 1
    assert [p["name"] for p in report["parts"]] == ["box"]


def test_a_part_in_pieces_gives_an_island_each(exe: Path, tmp_path: Path) -> None:
    shape = Shape()
    shape.add("scale", sheet(0.1), wrap_u=False, wrap_v=False, at=0.0)
    shape.add("gone", sheet(0.1), wrap_u=False, wrap_v=False, at=0.2)
    shape.face_part, shape.parts = [0] * len(shape.triangles), ["scale"]
    low = write_shape(tmp_path / "low.glb", shape)
    code, report, errors = unwrap(exe, low, shape.parts_file(), tmp_path / "out")
    assert code == 0, errors
    assert [p["name"] for p in report["parts"]] == ["scale#1", "scale#2"]
    assert report["sheet"]["islands"] == 2


def without(shape: Shape, gone: set[int]) -> Shape:
    """The shape without some quads (by the index of their first triangle / 2)."""
    kept = [t for i, t in enumerate(shape.triangles) if i // 2 not in gone]
    return Shape(shape.points, kept, [0] * len(kept), shape.parts)


def holed_wall(seed: int) -> Shape:
    """A bumpy tube or ball open at both ends, with small holes all over it."""
    r = np.random.default_rng(seed)
    around, rows = 24, 17 if seed % 2 else 15
    if seed % 2:
        grid = tube(0.06, 0.2, around, rows)
    else:
        tilt = np.linspace(-math.pi / 2 * 0.93, math.pi / 2 * 0.9, rows)
        grid = np.stack([tube(1, 0, around, 1)[0] * math.cos(t) * 0.1 for t in tilt])
        grid[:, :, 1] = (np.sin(tilt) * 0.1)[:, None]
    bump = np.ones((rows, around))
    v, u = np.meshgrid(np.arange(rows), np.arange(around), indexing="ij")
    for _ in range(5):
        height, turns, phase = 0.18 * r.standard_normal(), r.integers(1, 5), r.uniform(0, 6)
        wave = np.cos(u * 2 * math.pi / around * turns + phase)
        bump += height * wave * np.cos(v * r.uniform(0.2, 1.2) + r.uniform(0, 6))
    grid[:, :, [0, 2]] *= np.clip(bump, 0.3, 2)[:, :, None]
    shape = Shape()
    shape.add("wall", grid, wrap_u=True, wrap_v=False, at=0.0)
    gone: set[int] = set()
    for _ in range(r.integers(5, 40)):
        q = int(r.integers(around, (rows - 2) * around))
        if not {q + d + e for d in (0, 1, -1) for e in (0, around, -around)} & gone:
            gone.add(q)
    return without(shape, gone)


def ragged_dome(seed: int) -> Shape:
    """A cap of more or less than half a ball, with cells missing inside and along its border."""
    r = np.random.default_rng(seed)
    n = int(r.integers(8, 17))
    line = np.linspace(-1, 1, n + 1)
    x, y = np.meshgrid(line, line)
    x = x * r.uniform(0.5, 1)
    tilt, turn = np.hypot(x, y) * r.uniform(1.2, 2.6), np.arctan2(y, x)
    k = 1 + 0.15 * np.sin(turn * r.integers(2, 6) + r.uniform(0, 6)) * r.standard_normal()
    high = np.cos(tilt) * r.uniform(0.6, 2)
    grid = np.stack(
        [np.sin(tilt) * np.cos(turn) * k, np.sin(tilt) * np.sin(turn) * k, high], axis=2
    )
    grid = grid * 0.1 + r.normal(0, 0.0012, grid.shape)
    shape = Shape()
    shape.add("dome", grid, wrap_u=False, wrap_v=False, at=0.0)
    cells = r.choice(n * n, int(n * n * r.uniform(0.05, 0.35)), replace=False)
    return without(shape, {int(q) for q in cells})


@pytest.mark.parametrize(
    "shape",
    # The walls failed while a cut could meet a hole on two sides (it parted the island there), the
    # domes while a step looked only at the first time a border point meets the line of an edge.
    [
        *(holed_wall(seed) for seed in (0, 10, 12, 22)),
        *(ragged_dome(seed) for seed in (2, 80, 129)),
    ],
    ids=lambda shape: f"{shape.parts[0]}-{len(shape.triangles)}",
)
def test_ragged_parts_stay_whole_and_free_of_overlaps(
    exe: Path, tmp_path: Path, shape: Shape
) -> None:
    low = write_shape(tmp_path / "low.glb", shape)
    loose = {"used": 0.02, "stretch_p90": 99.0, "over_2": 1.0}
    code, report, errors = unwrap(
        exe, low, shape.parts_file(limits=loose, stretch=1.0), tmp_path / "out"
    )
    assert code == 0, errors
    assert report["sheet"]["islands"] == len(report["parts"])
    uv = read_glb(tmp_path / "out" / "low.glb")[2]
    assert (signed_area(uv) > 0).all()
    assert double_covered(uv) == 0


def test_a_part_may_touch_itself_in_a_point(exe: Path, tmp_path: Path) -> None:
    shape = Shape()
    shape.add("plate", sheet(0.1, 4), wrap_u=False, wrap_v=False, at=0.0)
    shape = without(shape, {5, 10})  # two cells that share a corner
    low = write_shape(tmp_path / "low.glb", shape)
    code, report, errors = unwrap(exe, low, shape.parts_file(), tmp_path / "out")
    assert code == 0, errors
    assert report["sheet"]["islands"] == 1


def test_a_result_below_a_limit_is_not_saved(exe: Path, tmp_path: Path) -> None:
    shape = Shape()
    ball(shape, "ball", 0.1, 0.0)
    low = write_shape(tmp_path / "low.glb", shape)
    parts = shape.parts_file(limits={"used": 0.99, "stretch_p90": 3.0, "over_2": 1.0})
    code, report, errors = unwrap(exe, low, parts, tmp_path / "out")
    assert code == 1
    assert not report["passed"] and not report["saved"]
    assert [c["name"] for c in report["checks"] if not c["pass"]] == ["used"]
    assert "used is" in errors
    assert not (tmp_path / "out").exists()


# ---------------------------------------------------------------------------------------------
# FBX


@dataclass
class FbxNode:
    name: str
    count: int
    data: bytes
    children: list[FbxNode]
    closed: bool

    def find(self, name: str) -> list[FbxNode]:
        return [c for c in self.children if c.name == name]


def read_fbx(data: bytes) -> tuple[int, list[FbxNode]]:
    version = struct.unpack_from("<I", data, 23)[0]
    form, width = ("<QQQB", 25) if version >= 7500 else ("<IIIB", 13)

    def node(at: int) -> tuple[FbxNode | None, int]:
        end, count, length, name = struct.unpack_from(form, data, at)
        if end == 0:
            return None, at + width
        start = at + width + name
        out = FbxNode(
            data[at + width : start].decode(), count, data[start : start + length], [], False
        )
        at = start + length
        while at < end:
            child, at = node(at)
            if child is None:
                out.closed = True
                break
            out.children.append(child)
        assert at == end
        return out, end

    nodes, at = [], 27
    while True:
        found, at = node(at)
        if found is None:
            break
        nodes.append(found)
    footer = data[at:]
    assert (at + len(footer) - 140) % 16 == 0 and struct.unpack_from(
        "<I", footer, len(footer) - 140
    )[0] == version
    return version, nodes


def write_fbx(version: int, nodes: list[FbxNode]) -> bytes:
    form, width = ("<QQQB", 25) if version >= 7500 else ("<IIIB", 13)
    out = bytearray(b"Kaydara FBX Binary  \0\x1a\0" + struct.pack("<I", version))

    def put(n: FbxNode) -> None:
        start = len(out)
        out.extend(b"\0" * width + n.name.encode() + n.data)
        for child in n.children:
            put(child)
        if n.closed:
            out.extend(b"\0" * width)
        struct.pack_into(form, out, start, len(out), n.count, len(n.data), len(n.name))

    for n in nodes:
        put(n)
    out.extend(
        b"\0" * width + b"\xfa\xbc\xab\x09\xd0\xc8\xd4\x66\xb1\x76\xfb\x83\x1c\xf7\x26\x7e\0\0\0\0"
    )
    out.extend(b"\0" * (16 - len(out) % 16) + struct.pack("<I", version) + b"\0" * 120)
    return bytes(out + b"\xf8\x5a\x8c\x6a\xde\xf5\xd9\x7e\xec\xe9\x0c\xe3\x75\x8f\x29\x0b")


def text(value: str) -> bytes:
    return b"S" + struct.pack("<I", len(value)) + value.encode()


def geometry_of(nodes: list[FbxNode]) -> FbxNode:
    objects = next(n for n in nodes if n.name == "Objects")
    return objects.find("Geometry")[0]


@pytest.mark.parametrize("version", [7400, 7500])
@pytest.mark.parametrize("has_uv", [True, False])
def test_an_fbx_keeps_every_byte_outside_its_uv(
    exe: Path, tmp_path: Path, version: int, has_uv: bool
) -> None:
    shape = Shape()
    shape.add("tube", tube(0.05, 0.2), wrap_u=True, wrap_v=False, at=0.0)
    ball(shape, "ball", 0.05, 0.3)
    first = write_shape(tmp_path / "low.glb", shape)
    code, _, errors = unwrap(exe, first, shape.parts_file(), tmp_path / "first")
    assert code == 0, errors

    # The same mesh as another program would leave it: with tangents, a colour layer or no UV.
    _, nodes = read_fbx((tmp_path / "first" / "low.fbx").read_bytes())
    geometry = geometry_of(nodes)
    layer = geometry.find("Layer")[0]
    entry = layer.children[-1]
    for name in ("LayerElementTangent", "LayerElementUnknown"):
        geometry.children.insert(
            3,
            FbxNode(
                name,
                1,
                b"I" + struct.pack("<i", 0),
                [FbxNode("Name", 1, text("x"), [], False)],
                True,
            ),
        )
        kind = FbxNode("Type", 1, text(name), [], False)
        layer.children.append(FbxNode("LayerElement", 0, b"", [kind, entry.children[1]], True))
    if not has_uv:
        geometry.children = [c for c in geometry.children if c.name != "LayerElementUV"]
        layer.children = [
            c
            for c in layer.children
            if not c.children or b"LayerElementUV" not in c.children[0].data
        ]
    source = tmp_path / "source.fbx"
    source.write_bytes(write_fbx(version, nodes))

    # Another density, so that the UV has to change.
    shape.parts[0] = {"name": "tube", "density": 1.5}
    code, report, errors = unwrap(exe, source, shape.parts_file(), tmp_path / "out")
    assert code == 0, errors
    written, after = read_fbx((tmp_path / "out" / "source.fbx").read_bytes())
    assert written == version
    new = geometry_of(after)
    assert [c.name for c in new.children].count("LayerElementUV") == 1
    assert not new.find("LayerElementTangent")

    def plain(g: FbxNode) -> list[FbxNode]:
        return [
            c
            for c in g.children
            if c.name not in ("LayerElementUV", "LayerElementTangent", "Layer")
        ]

    assert plain(new) == plain(geometry)
    kinds = [c.children[0].data[5:].decode() for c in new.find("Layer")[0].children if c.children]
    assert sorted(kinds) == [
        "LayerElementMaterial",
        "LayerElementNormal",
        "LayerElementUV",
        "LayerElementUnknown",
    ]
    new.children, geometry.children = [], []
    assert after == nodes

    # Both files hold the same triangles, UV and measures.
    for name in ("source.fbx", "source.glb"):
        parts = source.with_suffix(".parts.json")
        code, measured, errors = run(exe, "check", tmp_path / "out" / name, "--parts", parts)
        assert code == 0, errors
        assert measured["sheet"] == report["sheet"]
        assert [p["stretch"] for p in measured["parts"]] == [p["stretch"] for p in report["parts"]]


def test_the_same_input_gives_the_same_bytes(exe: Path, tmp_path: Path) -> None:
    shape = Shape()
    ball(shape, "ball", 0.1, 0.0)
    low = write_shape(tmp_path / "low.glb", shape)
    outputs = []
    for folder in ("a", "b"):
        code, report, errors = unwrap(exe, low, shape.parts_file(), tmp_path / folder)
        assert code == 0, errors
        outputs.append(report["outputs"])
    assert outputs[0] == outputs[1]


def many() -> Shape:
    """The solids, and 14 tubes and plates of many sizes between them."""
    shape = solids()
    for i in range(7):
        side = tube(0.02 + 0.01 * i, 0.30 - 0.03 * i, along=4)
        shape.add(f"tube_{i}", side, wrap_u=True, wrap_v=False, at=1.5 + 0.3 * i)
        plate = sheet(0.05 + 0.03 * i, cells=3) * (1.0, 0.4, 1.0)
        shape.add(f"plate_{i}", plate, wrap_u=False, wrap_v=False, at=3.6 + 0.3 * i)
    return shape


# Where the islands lie, low u and low v, as the first version of the command placed them.
PLACES = {
    "ball": [0.0049, 0.2705],
    "tube": [0.3018, 0.5693],
    "claw": [0.5713, 0.0049],
    "ring": [0.0049, 0.0049],
    "plate": [0.5986, 0.5684],
    "tube_0": [0.8203, 0.1406],
    "plate_0": [0.0049, 0.0557],
    "tube_1": [0.792, 0.5684],
    "plate_1": [0.0049, 0.2246],
    "tube_2": [0.0049, 0.7598],
    "plate_2": [0.0049, 0.0049],
    "tube_3": [0.0049, 0.5576],
    "plate_3": [0.6553, 0.9395],
    "tube_4": [0.4668, 0.2734],
    "plate_4": [0.2227, 0.209],
    "tube_5": [0.2441, 0.8535],
    "plate_5": [0.5986, 0.7617],
    "tube_6": [0.4639, 0.4482],
    "plate_6": [0.6553, 0.8447],
}


def test_the_islands_lie_where_they_always_did(exe: Path, tmp_path: Path) -> None:
    """The packing may be made faster and not different: a mesh unwrapped again keeps its UVs, and
    the maps painted on them. On any number of threads."""
    shape = many()
    low = write_shape(tmp_path / "low.glb", shape)
    code, report, errors = unwrap(exe, low, shape.parts_file(), tmp_path / "out")
    assert code == 0, errors
    places = {part["name"]: part["box"][:2] for part in report["parts"]}
    assert places == PLACES


# ---------------------------------------------------------------------------------------------
# Refusals


def test_what_cannot_be_unwrapped_is_refused(exe: Path, tmp_path: Path) -> None:
    shape = Shape()
    shape.add("plate", sheet(0.1, 2), wrap_u=False, wrap_v=False, at=0.0)
    low = write_shape(tmp_path / "low.glb", shape)
    out = tmp_path / "out"

    def refused(mesh: Path, parts: dict[str, Any], says: str, folder: Path = out) -> None:
        code, _, errors = unwrap(exe, mesh, parts, folder)
        assert code == 1 and says in errors, errors
        assert not out.exists()

    good = shape.parts_file()
    refused(low, {**good, "face_part": [0]}, "face_part has 1 faces, the mesh 8")
    refused(low, {**good, "face_part": [1] * 8}, "names part 1 of 1")
    refused(low, {**good, "parts": ["plate", "other"]}, "part 'other' has no face")
    refused(low, {**good, "parts": ["plate", "plate"], "face_part": [0, 1] * 4}, "listed twice")
    refused(low, {**good, "gap": 3}, "gap is not known")
    refused(low, {**good, "schema": "x"}, "uzpainter/uv-parts/1")
    refused(low, {**good, "parts": [{"name": "plate", "density": 0}]}, "density must be from")
    refused(low, {**good, "gap_px": 900, "border_px": 600}, "do not fit")
    before = low.read_bytes()
    refused(low, good, "it would be replaced", tmp_path)
    assert low.read_bytes() == before

    twice = Shape(
        shape.points,
        [*shape.triangles, shape.triangles[0], shape.triangles[0]],
        [0] * 10,
        ["plate"],
    )
    refused(write_shape(tmp_path / "three.glb", twice), twice.parts_file(), "part 'plate': ")
    flat = Shape(
        [*shape.points, (0.0, 0.0, 0.0)], [*shape.triangles, (0, 1, 1)], [0] * 9, ["plate"]
    )
    refused(write_shape(tmp_path / "flat.glb", flat), flat.parts_file(), "repeats a vertex")

    quad = FbxGeometry(
        1, "Quad", [(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0)], [[0, 1, 2], [0, 2, 3]]
    )
    ascii_fbx = tmp_path / "ascii.fbx"
    ascii_fbx.write_text(fbx_ascii([quad], [FbxModel(2, "Quad", 1)], {}), encoding="utf-8")
    refused(ascii_fbx, {**good, "face_part": [0, 0]}, "ASCII")

    code, _, errors = run(exe, "unwrap", low)
    assert code == 2 and "usage:" in errors
    code, _, errors = run(exe, "check", tmp_path / "missing.glb")
    assert code == 1 and "cannot read" in errors


# ---------------------------------------------------------------------------------------------
# uv check against UVs whose measures are known by hand


def plate_with(path: Path, uvs: list[list[tuple[float, float]]]) -> Path:
    """Right triangles of 10 cm legs, one per UV triangle, each on its own points."""
    points, corners = [], []
    for i, uv in enumerate(uvs):
        for (x, y), p in zip(((0.0, 0.0), (0.1, 0.0), (0.0, 0.1)), uv, strict=True):
            points.append((i * 0.2 + x, y, 0.0))
            corners.append((p[0], 1.0 - p[1]))
    primitive = Primitive(
        positions=points, indices=list(range(len(points))), uvs=corners, material=0
    )
    document, blob = gltf_document([[primitive]], [GltfNode(name="P", mesh=0)], ["M"], [0])
    return write_glb(path, document, blob)


def test_check_measures_what_a_file_holds(exe: Path, tmp_path: Path) -> None:
    square = [(0.25, 0.25), (0.5, 0.25), (0.25, 0.5)]
    apart = [(0.625, 0.25), (0.875, 0.25), (0.625, 0.5)]
    code, report, _ = run(exe, "check", plate_with(tmp_path / "good.glb", [square, apart]))
    sheet_ = report["sheet"]
    assert code == 1  # half the sheet is not used
    assert [c["name"] for c in report["checks"] if not c["pass"]] == ["used"]
    assert (sheet_["islands"], sheet_["gap_px"], sheet_["border_px"]) == (2, 512.0, 512.0)
    assert sheet_["used"] == 0.0625
    assert sheet_["stretch"]["p90"] == 1.0
    assert sheet_["px_per_cm"]["p50"] == 102.4

    wide = [(0.625, 0.25), (0.875, 0.25), (0.625, 0.35)]
    turned = [(0.25, 0.6), (0.25, 0.8), (0.45, 0.6)]
    empty = [(0.6, 0.6), (0.7, 0.6), (0.8, 0.6)]
    beyond = [(0.9, 0.9), (1.1, 0.9), (0.9, 0.95)]
    across = [(0.3, 0.3), (0.4, 0.3), (0.3, 0.4)]
    mesh = plate_with(tmp_path / "bad.glb", [square, wide, turned, empty, beyond, across])
    code, report, errors = run(exe, "check", mesh)
    sheet_ = report["sheet"]
    assert code == 1
    assert sheet_["overlapping_pairs"] == 1 and sheet_["overlap_samples"] == [[0, 5]]
    assert (sheet_["flipped"], sheet_["zero_area"], sheet_["outside"]) == (1, 1, 1)
    assert sheet_["border_px"] == pytest.approx(-0.1 * 4096, abs=1e-2)
    failed = {c["name"] for c in report["checks"] if not c["pass"]}
    assert {"overlapping_pairs", "flipped", "zero_area", "outside", "border_px"} <= failed
    assert all(name in errors for name in failed)
