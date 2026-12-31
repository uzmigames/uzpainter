# ruff: noqa: B023, B905, E501, E731
"""The first experiment of the Uz surface format, as pictures only: no engine, no native code.

    python detail_experiment.py            everything
    python detail_experiment.py tiles      one step: tiles, plane, face, shoulder, wide, compare, clean

A detail layer is arithmetic in the shader. Here the same arithmetic is done texel by texel into large maps, and
`UzPainter.exe look` takes the picture. Three versions of the Abyssal Gargoyle, same mesh, views and light:
    today   the 4K masters
    plain   the masters at 2K
    detail  the masters at 2K, plus four shared 512 tiles laid by a 512 map of weights

Everything is written beside this file. The large files start with "_", "Near_" or "Rest_" and are deleted at the end.
"""

import ctypes
import json
import random
import struct
import subprocess
import sys
import time
from pathlib import Path

import cv2
import numpy as np
from scipy.ndimage import distance_transform_edt, gaussian_filter, minimum_filter
from scipy.sparse import coo_matrix
from scipy.sparse.csgraph import connected_components
from scipy.spatial import cKDTree

HERE = Path(__file__).resolve().parent
EXE = HERE.parents[3] / "zig-out/release/bin/UzPainter.exe"
ASSETS = Path("G:/UzmiGames/Assets3D")
CREATURE = ASSETS / "Creatures/Demons/Abyssal Gargoyle"
MESH = CREATURE / "Final/SKM_AbyssalGargoyle.glb"
MASTER = str(CREATURE / "Final/master/T_AbyssalGargoyle_Body_{}.png")
ID_MAP = CREATURE / "Project/00-Body/Stages/04-bake/a1/maps/Abyssal Gargoyle_Body_ID.png"
SWATCHES = CREATURE / "Concept/Swatches"
PLAN = CREATURE / "Docs/analysis/uzpainter-variation/Gargoyle_v3_plan.json"
LIGHT = [
    "--light",
    ASSETS / "Pipeline/render/Render-Comparison-Standard.json",
    "--preset",
    "ref_match",
]

VERSIONS = ("today", "plain", "detail")
NAMES = {"today": "today: 4K", "plain": "2K, no detail", "detail": "2K + detail"}

# One sheet covers 8.03 m of this creature, so 64 repeats of 512 texels are 12.6 cm a tile and 0.245 mm a texel,
# and a sheet of 32768 has exactly one texel for each texel of the tile.
REPEATS, TILE, FINEST = 64, 512, 32768
SLOTS = ("skin", "veins", "horn", "crust")
# What the material says of each slot: how strongly the tile changes the light and dark, the relief and the roughness.
# The first try had the full relief of the tiles: the wet skin turned dry and the crust lost its shine.
STRENGTH = {
    "skin": (0.16, 0.45, 0.10),
    "veins": (0.34, 0.45, 0.10),
    "horn": (0.26, 0.45, 0.12),
    "crust": (0.30, 0.55, 0.10),
}
# Which tile lies on each region of the ID map, and how much of it.
REGIONS = {
    "Skin": ("skin", 1.0),
    "Ear": ("skin", 0.8),
    "Mouth": ("skin", 0.5),
    "Membrane": ("veins", 1.0),
    "Crust": ("crust", 1.0),
    "Horn": ("horn", 1.0),
    "Strut": ("horn", 0.4),
    "Knob": ("horn", 1.0),
    "Claw": ("horn", 0.7),
    "Tusk": ("horn", 0.6),
    "Eye": None,
}

# The game's picture is 1280 wide and 16 m across at 19 m (Assets3D, Docs/Direction/art.md): a view is 0.842 of its distance wide.
WIDE = 16 / 19
SIZE = 1920
# name: azimuth, elevation, centre, distance, then the left top corner of the crop and its size in the picture
VIEWS = {
    "face-0.5m": (20, -3, (-0.27, -0.45, 2.46), 0.5, (560, 200, 800, 1000)),
    "shoulder-2m": (25, 15, (0.70, 0.20, 2.60), 2.0, (560, 200, 800, 1000)),
    "open-map-4.5m": (30, 12, (-0.30, 0.30, 1.70), 4.5, (560, 200, 800, 1000)),
    "dungeon-19m": (35, 52, (-0.30, 0.60, 1.20), 19.0, (600, 400, 720, 560)),
    "far-20m": (20, 8, (-0.30, 0.60, 1.65), 20.0, (600, 400, 720, 560)),
}
# step: its views, the side of the whole sheet its maps are baked for
STEPS = {
    "face": (("face-0.5m",), 32768),
    "shoulder": (("shoulder-2m",), 16384),
    "wide": (("open-map-4.5m", "dungeon-19m", "far-20m"), 8192),
}


def read(path):
    image = cv2.imread(str(path), cv2.IMREAD_UNCHANGED)
    if image is None:
        raise SystemExit(f"cannot read {path}")
    return cv2.cvtColor(image, cv2.COLOR_BGR2RGB) if image.ndim == 3 else image


def write(name, image, *how):
    if not cv2.imwrite(
        str(HERE / name),
        image if image.ndim == 2 else cv2.cvtColor(image, cv2.COLOR_RGB2BGR),
        list(how),
    ):
        raise SystemExit(f"cannot write {name}")


def to_linear(v):
    return np.where(v <= 0.04045, v / 12.92, ((v + 0.055) / 1.055) ** 2.4).astype(np.float32)


def to_srgb(v):
    v = np.clip(v, 0, 1)
    return np.where(v <= 0.0031308, v * 12.92, 1.055 * v ** (1 / 2.4) - 0.055).astype(np.float32)


CODES = to_linear(np.arange(256) / 255.0)


def codes(v):
    return np.round(np.clip(v, 0, 1) * 255).astype(np.uint8)


def unit(slope):
    n = np.dstack([slope, np.ones(slope.shape[:2], np.float32)])
    return n / np.linalg.norm(n, axis=2, keepdims=True)


def slope_of(xy):
    return xy / np.sqrt(np.maximum(1 - (xy**2).sum(2, keepdims=True), 0.04))


# The tiles


def blur(a, sigma):
    return gaussian_filter(a, sigma, mode="wrap")


def noise(rng, sigma, stretch=(1, 1)):
    n = gaussian_filter(
        rng.standard_normal((TILE, TILE)), (sigma * stretch[0], sigma * stretch[1]), mode="wrap"
    )
    return (n - n.mean()) / n.std()


def cells(rng, across, warp):
    """Distances to the three nearest points of a jittered grid that wraps, seen through `warp`."""
    step = TILE / across
    y, x = np.mgrid[:across, :across]
    points = (
        np.stack(
            [
                (y + rng.uniform(-0.1, 1.1, y.shape)) * step,
                (x + rng.uniform(-0.1, 1.1, x.shape)) * step,
            ],
            -1,
        ).reshape(-1, 2)
        % TILE
    )
    y, x = np.mgrid[:TILE, :TILE].astype(float)
    d, _ = cKDTree(points, boxsize=TILE).query(
        np.stack([y + warp[0], x + warp[1]], -1).reshape(-1, 2) % TILE, k=3
    )
    return d.reshape(TILE, TILE, 3) / step


def skin_heights():
    rng = np.random.default_rng(7)
    warp = [noise(rng, 14) * 7 + noise(rng, 4) * 1.6 for _ in range(2)]
    big, small = cells(rng, 21, warp), cells(rng, 54, [w * 0.7 for w in warp])
    deep = np.clip(0.75 + 0.18 * noise(rng, 14), 0.45, 1.2)
    fold = np.exp(-(((big[..., 1] - big[..., 0]) / 0.16) ** 2)) * deep
    fine = np.exp(-(((small[..., 1] - small[..., 0]) / 0.22) ** 2)) * np.clip(
        0.6 + 0.2 * noise(rng, 12), 0.3, 1.1
    )
    # A pore sits where three folds meet, but not at each of them.
    meet = big[..., 2] - big[..., 0]
    at = (
        (minimum_filter(meet, 7, mode="wrap") == meet)
        & (meet < 0.2)
        & (rng.random(meet.shape) < 0.55)
    )
    pores = blur(at * rng.uniform(0.5, 1.0, at.shape), 1.9) * 2 * np.pi * 1.9**2
    dome = -0.35 * big[..., 0] ** 2
    height = (
        dome
        - 0.55 * fold
        - 0.22 * fine
        - 0.9 * np.minimum(pores, 1)
        + 0.05 * noise(rng, 1.2)
        + 0.05 * noise(rng, 7)
    )
    dark = -0.5 * fold - 0.2 * fine - 1.1 * np.minimum(pores, 1) + 0.12 * noise(rng, 5)
    return height, dark, -dark


def horn_heights():
    """Fibres that run up the sheet, some split open, with a few pores drawn long."""
    rng = np.random.default_rng(11)
    y, x = np.mgrid[:TILE, :TILE]
    bend = noise(rng, 26, (2.2, 1)) * 5 + noise(rng, 9, (3, 1)) * 1.2
    row, column = y.reshape(-1), np.round(x + bend).astype(int).reshape(-1) % TILE
    along = lambda a: a[row, column].reshape(TILE, TILE)
    fibre = (
        0.5 * noise(rng, 1.1, (28, 1))
        + 0.7 * noise(rng, 2.4, (22, 1))
        + 0.6 * noise(rng, 6, (9, 1))
    )
    split = np.clip(noise(rng, 1.3, (22, 1)) - 1.7, 0, 1.2)
    pits = np.clip(noise(rng, 1.5, (3.5, 1)) - 2.3, 0, 1)
    flakes = noise(rng, 1.3, (2.5, 1))
    height = along(blur(fibre - 1.6 * split - 1.6 * pits + 0.16 * flakes, 0.5))
    dark = along(0.45 * fibre - 1.6 * split - 1.6 * pits) + 0.2 * noise(rng, 8)
    return height, dark, along(-0.4 * fibre + 1.2 * split + 0.35 * flakes)


def vein_heights():
    """The creature's membrane sample, laid small: its vessels darken, the taut skin between them hardly moves."""
    height, _, rough = from_swatch("membrane2")
    image = cv2.resize(
        read(SWATCHES / "membrane2_tile.png")[..., :3].astype(np.float32),
        (TILE, TILE),
        interpolation=cv2.INTER_AREA,
    )
    vessel = image[..., 0] - image[..., 1]  # they are the red in it
    vessel = vessel - blur(vessel, 14)
    vessel = np.clip(vessel / np.sqrt(blur(vessel**2, 40)), -0.6, 3)
    return 0.6 * height + 0.5 * blur(vessel, 0.8), 0.25 * height - vessel, rough - 0.5 * vessel


def swatch(name, part):
    image = read(SWATCHES / f"{name}_{part}.png")
    image = (
        image[..., :3].astype(np.float32).mean(2) if image.ndim == 3 else image.astype(np.float32)
    )
    return cv2.resize(image, (TILE, TILE), interpolation=cv2.INTER_AREA).astype(float)


def from_swatch(name, coarsest=12.0):
    """The creature's own material sample, laid much smaller, without what is coarse enough for the base to hold."""
    out = []
    for part in ("height", "tile", "rough"):
        a = swatch(name, part)
        a = a - blur(a, coarsest)
        # Even strength all over: a strong place would be seen again at every repeat.
        a = a / (np.sqrt(blur(a**2, 40)) + 1e-6)
        out.append(2.2 * np.tanh(a / 2.2))
    height, colour, rough = out
    return height, 0.5 * height + 0.5 * colour, rough


def make_tile(name):
    height, dark, rough = {
        "skin": skin_heights,
        "veins": vein_heights,
        "horn": horn_heights,
        "crust": lambda: from_swatch("carapace"),
    }[name]()
    height = blur(height, 0.6)
    slope = np.dstack(
        [
            np.roll(height, 1, 1) - np.roll(height, -1, 1),
            np.roll(height, -1, 0) - np.roll(height, 1, 0),
        ]
    )
    slope *= {"skin": 0.30, "veins": 0.24, "horn": 0.28, "crust": 0.38}[name] / np.sqrt(
        (slope**2).mean()
    )
    slope *= np.minimum(1, 1.6 / np.maximum(np.linalg.norm(slope, axis=2, keepdims=True), 1e-6))
    normal = unit(slope.astype(np.float32))

    def half(a):
        a = np.clip((a - a.mean()) / a.std() * 0.17, -0.48, 0.48)
        return a - a.mean() + 0.5

    # R light and dark, G normal Y, B roughness, A normal X, all around 0.5
    tile = np.dstack([half(dark), normal[..., 1] / 2 + 0.5, half(rough), normal[..., 0] / 2 + 0.5])
    return np.round(tile * 255).astype(np.uint8)


def tiles():
    sheet = []
    for name in SLOTS:
        tile = make_tile(name)
        cv2.imwrite(str(HERE / f"tile-{name}.png"), tile[..., [2, 1, 0, 3]])
        jump = [
            np.abs(tile.astype(int) - np.roll(tile.astype(int), 1, a)).mean((1 - a, 2))
            for a in (0, 1)
        ]
        print(
            f"{name}: mean {np.round(tile.mean((0, 1)) / 255, 3)}, step across the edge / inside "
            f"{jump[0][0] / jump[0][1:].mean():.2f} {jump[1][0] / jump[1][1:].mean():.2f}"
        )
        sheet.append(tile)
    return sheet


def read_tile(name, side):
    tile = (
        cv2.imread(str(HERE / f"tile-{name}.png"), cv2.IMREAD_UNCHANGED)[..., [2, 1, 0, 3]].astype(
            np.float32
        )
        / 255
    )
    return cv2.resize(
        tile, (side, side), interpolation=cv2.INTER_AREA
    )  # whole halvings: the mip of that size


# The maps


def add_detail(slope, colour, rough, weights, rows, columns, side):
    """The shader of 03-proposal.md for one part of the sheet: the two largest weights of four."""
    tile_side = TILE * side // FINEST
    second = np.partition(weights, 2, axis=2)[..., 2:3]
    for i, name in enumerate(SLOTS):
        weight = np.where(
            (weights[..., i : i + 1] >= second) & (weights[..., i : i + 1] > 0.02),
            weights[..., i : i + 1],
            0,
        )
        if not weight.any():
            continue
        t = read_tile(name, tile_side)[np.ix_(rows % tile_side, columns % tile_side)]
        tone, relief, dull = STRENGTH[name]
        slope += slope_of(t[..., [3, 1]] * 2 - 1) * weight * relief
        colour *= 1 + (t[..., 0:1] * 2 - 1) * weight * tone
        rough += (t[..., 2:3] * 2 - 1) * weight * dull


class Source:
    """The masters of one version as the card would hold them, 8 bits a channel."""

    def __init__(self, version):
        colour, normal, orm, glow = (
            read(MASTER.format(n))[..., :3] for n in ("BaseColor", "Normal", "ORM", "Emissive")
        )
        if version != "today":
            half = lambda a: cv2.resize(a, (2048, 2048), interpolation=cv2.INTER_AREA)
            colour, glow = (codes(to_srgb(half(CODES[a]))) for a in (colour, glow))
            n = half(normal.astype(np.float32) / 127.5 - 1)
            normal = codes(n / np.linalg.norm(n, axis=2, keepdims=True) / 2 + 0.5)
            orm = codes(half(orm.astype(np.float32) / 255))
        self.colour, self.glow = CODES[colour], CODES[glow]
        self.normal, self.orm = normal.astype(np.float32) / 127.5 - 1, orm.astype(np.float32) / 255
        self.weights = weights() if version == "detail" else None

    def bake(self, rects, side, sheet, name):
        """Writes the maps of a sheet onto which `rects` (x, y, width, height, to x, to y) of the whole one are copied."""
        colour, glow, orm = (np.zeros((sheet, sheet, 3), np.uint8) for _ in range(3))
        normal = np.full((sheet, sheet, 3), (32768, 32768, 65535), np.uint16)
        for x, y, w, h, tx, ty in rects:
            for top in range(0, h, 1024):
                rows, columns = np.arange(y + top, y + min(top + 1024, h)), np.arange(x, x + w)

                def enlarged(a):
                    scale = a.shape[0] / side
                    u, v = np.meshgrid(
                        ((columns + 0.5) * scale - 0.5).astype(np.float32),
                        ((rows + 0.5) * scale - 0.5).astype(np.float32),
                    )
                    return cv2.remap(a, u, v, cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)

                c, g, m, s = (
                    enlarged(self.colour),
                    enlarged(self.glow),
                    enlarged(self.orm),
                    slope_of(enlarged(self.normal)[..., :2]),
                )
                if self.weights is not None:
                    add_detail(s, c, m[..., 1:2], enlarged(self.weights), rows, columns, side)
                to = np.s_[ty + top : ty + top + len(rows), tx : tx + w]
                colour[to], glow[to], orm[to] = codes(to_srgb(c)), codes(to_srgb(g)), codes(m)
                normal[to] = np.round((unit(s) / 2 + 0.5) * 65535).astype(np.uint16)
        for word, image in (
            ("BaseColor", colour),
            ("Emissive", glow),
            ("ORM", orm),
            ("Normal", normal),
        ):
            write(f"{name}_{word}.png", image, cv2.IMWRITE_PNG_COMPRESSION, 1)


def weights():
    """The `_detail` map: a quarter of the side of the 2K base, one weight for each slot."""
    ids = read(ID_MAP)[..., :3].astype(int)
    regions = json.loads(PLAN.read_text(encoding="utf-8"))["regions"]
    away = np.stack([np.abs(ids - np.array(r["id"])).sum(2) for r in regions], -1)
    which = np.where(away.min(2) <= 30, away.argmin(2), -1)
    rows, columns = distance_transform_edt(which < 0, return_distances=False, return_indices=True)
    which = which[rows, columns]
    out = np.zeros((*which.shape, 4), np.float32)
    for i, region in enumerate(regions):
        if REGIONS[region["name"]]:
            slot, much = REGIONS[region["name"]]
            out[which == i, SLOTS.index(slot)] = much
    return codes(cv2.resize(out, (512, 512), interpolation=cv2.INTER_AREA)).astype(np.float32) / 255


# The mesh


def read_mesh():
    data = MESH.read_bytes()
    length = struct.unpack_from("<I", data, 12)[0]
    head, body = json.loads(data[20 : 20 + length]), data[28 + length :]

    def values(index):
        a = head["accessors"][index]
        view = head["bufferViews"][a["bufferView"]]
        kind, width = (
            {5126: "<f4", 5125: "<u4", 5123: "<u2"}[a["componentType"]],
            {"SCALAR": 1, "VEC2": 2, "VEC3": 3}[a["type"]],
        )
        return np.frombuffer(
            body, kind, a["count"] * width, view.get("byteOffset", 0) + a.get("byteOffset", 0)
        ).reshape(-1, width)

    part = head["meshes"][0]["primitives"][0]
    return [values(part["attributes"][n]) for n in ("POSITION", "NORMAL", "TEXCOORD_0")] + [
        values(part["indices"]).reshape(-1, 3).astype(np.uint32)
    ]


def write_mesh(name, positions, normals, parts):
    """A still GLB: one primitive for each (material, uv, triangles)."""
    blob, views, accessors, primitives = b"", [], [], []

    def add(a, kind, component, **more):
        nonlocal blob
        views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": a.nbytes})
        accessors.append(
            {
                "bufferView": len(views) - 1,
                "componentType": component,
                "count": len(a),
                "type": kind,
                **more,
            }
        )
        blob += a.tobytes()
        return len(accessors) - 1

    for i, (_, uv, triangles) in enumerate(parts):
        used, triangles = np.unique(triangles, return_inverse=True)
        p = positions[used].astype("<f4")
        primitives.append(
            {
                "material": i,
                "attributes": {
                    "POSITION": add(p, "VEC3", 5126, min=p.min(0).tolist(), max=p.max(0).tolist()),
                    "NORMAL": add(normals[used].astype("<f4"), "VEC3", 5126),
                    "TEXCOORD_0": add(uv[used].astype("<f4"), "VEC2", 5126),
                },
                "indices": add(triangles.reshape(-1).astype("<u4"), "SCALAR", 5125),
            }
        )
    head = json.dumps(
        {
            "asset": {"version": "2.0"},
            "scene": 0,
            "scenes": [{"nodes": [0]}],
            "nodes": [{"mesh": 0}],
            "buffers": [{"byteLength": len(blob)}],
            "bufferViews": views,
            "accessors": accessors,
            "meshes": [{"primitives": primitives}],
            "materials": [{"name": m} for m, _, _ in parts],
        }
    ).encode()
    head += b" " * (-len(head) % 4)
    (HERE / name).write_bytes(
        struct.pack("<4sII", b"glTF", 2, 28 + len(head) + len(blob))
        + struct.pack("<I4s", len(head), b"JSON")
        + head
        + struct.pack("<I4s", len(blob), b"BIN\0")
        + blob
    )


def pack(boxes, sheet, cell=32):
    """The largest first, each at the first free place. Boxes of (x, y, width, height) to rects with the place on the sheet."""
    out, side = [None] * len(boxes), sheet // cell
    taken = np.zeros((side, side), np.int64)
    for i in sorted(range(len(boxes)), key=lambda i: -max(boxes[i][2:])):
        w, h = (-(-n // cell) for n in boxes[i][2:])
        sums = np.pad(taken.cumsum(0).cumsum(1), ((1, 0), (1, 0)))
        free = (
            np.argwhere(sums[h:, w:] - sums[:-h, w:] - sums[h:, :-w] + sums[:-h, :-w] == 0)
            if max(w, h) <= side
            else []
        )
        if not len(free):
            raise SystemExit("the parts in view do not fit on the sheet")
        y, x = free[0]
        taken[y : y + h, x : x + w] = 1
        out[i] = (*boxes[i], int(x) * cell, int(y) * cell)
    return out


def camera(view):
    azimuth, elevation = np.radians(view[0]), np.radians(view[1])
    toward = np.array(
        [
            np.sin(azimuth) * np.cos(elevation),
            -np.cos(azimuth) * np.cos(elevation),
            np.sin(elevation),
        ]
    )
    right = np.array([np.cos(azimuth), np.sin(azimuth), 0])
    return right, np.cross(toward, right), toward


def in_sight(corners, depths, reach):
    """The triangles that show, and two rings around them: drawn from the farthest to the nearest, in two orders."""
    pixels = np.round((corners / (2 * reach) + 0.5) * np.array([SIZE, SIZE * 0.72]) * 16).astype(
        np.int32
    )
    seen = np.zeros(len(corners), bool)
    for order in (depths.mean(1), depths.max(1)):
        ids = np.full((int(SIZE * 0.72), SIZE), -1, np.int32)
        for i in np.argsort(order):
            cv2.fillConvexPoly(ids, pixels[i], int(i), cv2.LINE_8, 4)
        seen[np.unique(ids[ids >= 0])] = True
    return seen


def mesh_for(view, side, sheet=8192, pad=16):
    """The mesh with the islands in view moved, not turned or scaled, onto a sheet of their own. Returns the rects."""
    positions, normals, uv, triangles = read_mesh()
    z_up = np.stack([positions[:, 0], -positions[:, 2], positions[:, 1]], 1) - np.array(view[2])
    right, up, toward = camera(view)
    corners = np.stack([z_up @ right, z_up @ up], 1)[triangles]
    reach = np.array([1, 0.72]) * view[3] * WIDE / 2 * 1.08
    inside = ((corners.max(1) > -reach) & (corners.min(1) < reach)).all(1)
    face = np.cross(
        z_up[triangles[:, 1]] - z_up[triangles[:, 0]], z_up[triangles[:, 2]] - z_up[triangles[:, 0]]
    )
    face /= np.maximum(np.linalg.norm(face, axis=1, keepdims=True), 1e-20)
    toward_us = np.flatnonzero(inside & (face @ toward > -0.05))
    near = np.zeros(len(triangles), bool)
    near[toward_us[in_sight(corners[toward_us], (z_up @ toward)[triangles[toward_us]], reach)]] = (
        True
    )
    _, point = np.unique(np.round(positions * 1e5).astype(np.int64), axis=0, return_inverse=True)
    point = point.reshape(-1)[triangles]
    for _ in range(2):
        near = np.isin(point, point[near]).any(1)
    shown = triangles[near]
    _, same = np.unique(np.round(uv * 1e6).astype(np.int64), axis=0, return_inverse=True)
    links = same.reshape(-1)[shown]
    graph = coo_matrix(
        (
            np.ones(len(shown) * 2),
            (np.r_[links[:, 0], links[:, 1]], np.r_[links[:, 1], links[:, 2]]),
        ),
        shape=(same.max() + 1,) * 2,
    )
    island = connected_components(graph, directed=False)[1][links[:, 0]]
    names, island = np.unique(island, return_inverse=True)
    boxes = []
    for i in range(len(names)):
        at = uv[shown[island == i]].reshape(-1, 2) * side
        low = np.floor(at.min(0)).astype(int) - pad
        boxes.append((*low, *(np.ceil(at.max(0)).astype(int) + pad - low)))
    rects = pack(boxes, sheet)
    # Each island gets vertices of its own, so that one that lies in two pieces can move twice.
    moved, flat = np.arange(len(shown) * 3, dtype=np.uint32).reshape(-1, 3), shown.reshape(-1)
    shift = np.array([(r[4] - r[0], r[5] - r[1]) for r in rects])[np.repeat(island, 3)]
    new_uv = (uv[flat] * side + shift) / sheet
    count = len(positions)
    whole = np.vstack([uv, new_uv])
    weld = np.unique(np.c_[flat, island.repeat(3)], axis=0, return_index=True, return_inverse=True)
    moved = weld[1][weld[2].reshape(-1)].reshape(-1, 3) + count
    write_mesh(
        "_mesh.glb",
        np.vstack([positions, positions[flat]]),
        np.vstack([normals, normals[flat]]),
        [("Near", whole, moved), ("Rest", whole, triangles[~near])],
    )
    print(
        f"{len(shown)} triangles in view, {len(rects)} pieces, {sum(r[2] * r[3] for r in rects) / sheet**2:.0%} of the sheet"
    )
    return rects


# The pictures


def look(table):
    busy = subprocess.run(["tasklist"], capture_output=True, text=True, errors="replace").stdout
    busy = sorted({line.split()[0] for line in busy.splitlines() if line.startswith("uzp-")})
    (HERE / "_views.json").write_text(json.dumps(table))
    start = time.time()
    done = subprocess.run(
        [
            str(a)
            for a in (
                EXE,
                "look",
                HERE / "_mesh.glb",
                "--maps",
                HERE,
                "--out",
                HERE,
                "--views",
                HERE / "_views.json",
                "--size",
                SIZE,
                *LIGHT,
            )
        ],
        capture_output=True,
        text=True,
        errors="replace",
    )
    if done.returncode:
        raise SystemExit(done.stderr)
    print(
        f"look: {time.time() - start:.0f} s; tests running beside it: {', '.join(busy) or 'none'}"
    )
    for name in [
        "look.png",
        "look-basecolor.png",
        "look-report.json",
        *(f"{v}-basecolor.png" for v in table),
    ]:
        (HERE / name).unlink(missing_ok=True)


def row(view):
    return [view[0], view[1], list(view[2]), view[3] * WIDE]


def render(step, versions=VERSIONS):
    names, side = STEPS[step]
    if step == "wide":
        positions, normals, uv, triangles = read_mesh()
        # One triangle is the second material, so that the maps are found by its name and not by the last word alone.
        write_mesh(
            "_mesh.glb",
            positions,
            normals,
            [("Near", uv, triangles[1:]), ("Rest", uv, triangles[:1])],
        )
        rects = [(0, 0, side, side, 0, 0)]
    else:
        rects = mesh_for(VIEWS[names[0]], side)
    for version in versions:
        start = time.time()
        source = Source(version)
        if version == "today":
            source.bake(
                [(0, 0, 2048, 2048, 0, 0)], 2048, 2048, "Rest"
            )  # out of view; the same in the three versions
        source.bake(rects, side, 8192, "Near")
        print(f"{step} {version}: maps in {time.time() - start:.0f} s")
        look({n: row(VIEWS[n]) for n in names})
        for n in names:
            (HERE / f"{n}.png").replace(HERE / f"_{n}_{version}.png")


def plane():
    """The four tiles, three repeats a side, on a flat piece of 75 cm, with the colour and gloss of their material."""
    side, base = (
        TILE * 3,
        {
            "skin": ((150, 118, 111), 0.4),
            "veins": ((120, 34, 32), 0.45),
            "horn": ((120, 104, 82), 0.5),
            "crust": ((62, 54, 52), 0.6),
        },
    )
    colour, orm, normal = (
        np.zeros((side * 2, side * 2, 3), np.uint8),
        np.zeros((side * 2, side * 2, 3), np.uint8),
        np.zeros((side * 2, side * 2, 3), np.uint16),
    )
    at = np.arange(side)
    for i, name in enumerate(SLOTS):
        s, c = (
            np.zeros((side, side, 2), np.float32),
            np.ones((side, side, 3), np.float32) * CODES[list(base[name][0])],
        )
        m, w = (
            np.ones((side, side, 3), np.float32) * (1, base[name][1], 0),
            np.zeros((side, side, 4), np.float32),
        )
        m, w[..., i] = m.astype(np.float32), 1
        add_detail(s, c, m[..., 1:2], w, at, at, FINEST)
        to = np.s_[i // 2 * side : (i // 2 + 1) * side, i % 2 * side : (i % 2 + 1) * side]
        colour[to], orm[to], normal[to] = (
            codes(to_srgb(c)),
            codes(m),
            np.round((unit(s) / 2 + 0.5) * 65535).astype(np.uint16),
        )
    for name in ("Near", "Rest"):
        for word, image in (("BaseColor", colour), ("ORM", orm), ("Normal", normal)):
            write(f"{name}_{word}.png", image, cv2.IMWRITE_PNG_COMPRESSION, 1)
        (HERE / f"{name}_Emissive.png").unlink(missing_ok=True)
    half = side * 2 * 0.000245 / 2
    p = np.array([(-half, half, 0), (-half, -half, 0), (half, -half, 0), (half, half, 0)])
    write_mesh(
        "_mesh.glb",
        p,
        np.tile((0, 0, 1.0), (4, 1)),
        [
            ("Near", np.array([(0, 0), (0, 1), (1, 1), (1, 0.0)]), np.array([(0, 1, 2)])),
            ("Rest", np.array([(0, 0), (0, 1), (1, 1), (1, 0.0)]), np.array([(0, 2, 3)])),
        ],
    )
    look({"tiles-on-a-plane": [0, 0, [0, 0, 0], half * 2 / 0.72]})
    picture = read(HERE / "tiles-on-a-plane.png")
    edge = (picture.shape[1] - picture.shape[0]) // 2
    (HERE / "tiles-on-a-plane.png").unlink()
    save_jpg("tiles-on-a-plane.jpg", picture[:, edge : edge + picture.shape[0]])


def save_jpg(name, picture):
    for quality in range(94, 40, -4):
        write(name, picture, cv2.IMWRITE_JPEG_QUALITY, quality)
        if (HERE / name).stat().st_size < 600_000:
            return


def label(picture, text):
    bar = np.full((44, picture.shape[1], 3), 24, np.uint8)
    cv2.putText(bar, text, (14, 31), cv2.FONT_HERSHEY_SIMPLEX, 0.9, (235, 235, 235), 2, cv2.LINE_AA)
    return np.vstack([bar, picture])


def compare():
    rng, key = (
        random.Random(20261231),
        ["Which version each letter is. Look at the pictures named *-ABC.jpg first.", ""],
    )
    gap = lambda parts: np.hstack(
        [q for p in parts for q in (np.full((p.shape[0], 6, 3), 24, np.uint8), p)][1:]
    )
    for name, view in VIEWS.items():
        x, y, w, h = view[4]
        crops = {v: read(HERE / f"_{name}_{v}.png")[y : y + h, x : x + w] for v in VERSIONS}
        order = list(VERSIONS)
        rng.shuffle(order)
        key.append(
            f"{name}: " + ", ".join(f"{letter} = {NAMES[v]}" for letter, v in zip("ABC", order))
        )
        save_jpg(
            f"{name}-ABC.jpg", gap([label(crops[v], letter) for letter, v in zip("ABC", order)])
        )
        save_jpg(f"{name}-named.jpg", gap([label(crops[v], NAMES[v]) for v in VERSIONS]))
        light = {v: crops[v].astype(float).mean() for v in VERSIONS}
        apart = lambda a, b: np.abs(crops[a].astype(float) - crops[b]).mean()
        print(
            f"{name}: mean of 255 "
            + " ".join(f"{v} {light[v]:.1f}" for v in VERSIONS)
            + f"; mean difference today-plain {apart('today', 'plain'):.2f}, today-detail {apart('today', 'detail'):.2f}, plain-detail {apart('plain', 'detail'):.2f}"
        )
    (HERE / "which-is-which.txt").write_text("\n".join(key) + "\n", encoding="utf-8")


def clean():
    for pattern in ("_*", "Near_*", "Rest_*"):
        for file in HERE.glob(pattern):
            if file.is_file():
                file.unlink()


def main():
    cv2.setNumThreads(6)
    kernel = ctypes.windll.kernel32
    kernel.GetCurrentProcess.restype = ctypes.c_void_p
    kernel.SetProcessAffinityMask(
        ctypes.c_void_p(kernel.GetCurrentProcess()), ctypes.c_size_t(0x3F)
    )  # `look` has no --threads; it inherits this
    steps = {
        "tiles": tiles,
        "plane": plane,
        **{s: (lambda s=s: render(s)) for s in STEPS},
        "compare": compare,
    }
    asked = sys.argv[1:] or [*steps, "clean"]
    for step in asked:
        start = time.time()
        if (
            ":" in step
        ):  # `face:detail` renders one version again, with the large files of a run that was not cleaned
            name, version = step.split(":")
            steps[step] = lambda name=name, version=version: render(name, (version,))
        {**steps, "clean": clean}[step]()
        print(f"== {step}: {time.time() - start:.0f} s", flush=True)


if __name__ == "__main__":
    main()
