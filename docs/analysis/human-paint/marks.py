"""Marks of human skin as flat alphas: scars, small marks, make-up and painted hair.

    python marks.py                  all of them on one sheet, marks.jpg
    python marks.py --part hair      one part, to tmp/scratch/marks_hair.png

Every mark is a function of a Grid (millimetres), a seed and a few settings. It returns a Mark:
  colour, shine   change in Lab and in roughness, both times `amount`
  amount          0..1, the outline of colour and shine
  relief          mm, out of the skin is positive; it has an outline of its own
  keep            how much of the skin's own pores is left (1 all, 0 none)
  cavity          0..1, small shadows: they take from shine and fill light, never from the colour
A mark that changes nothing of one kind has 0 there (1 in keep). Skin, lips and light at the end are
only for the sheet.
"""

from __future__ import annotations

import argparse
from collections.abc import Callable, Sequence
from dataclasses import dataclass
from pathlib import Path
from typing import Any

import numpy as np
import numpy.typing as npt
from PIL import Image, ImageDraw, ImageFont
from scipy.interpolate import CubicSpline  # type: ignore[import-untyped]
from scipy.ndimage import gaussian_filter, map_coordinates  # type: ignore[import-untyped]
from scipy.spatial import cKDTree  # type: ignore[import-untyped]

Array = npt.NDArray[np.float64]
Field = Callable[[Array, Array], Array]
Lab = tuple[float, float, float]
Points = Sequence[tuple[float, float]]
Layer = tuple[Array, Sequence[Array | float], Array | float]
HERE = Path(__file__).resolve().parent
CONCEPT = Path("G:/UzmiGames/Assets3D/Races/Humans/Concept")
SKIN: Lab = (56.0, 17.0, 18.0)
ROUGH = 0.46


# ---------------------------------------------------------------- grid, noise, lines


class Grid:
    """A flat piece of skin: x to the right and y down, in mm."""

    def __init__(self, width: float, height: float, per_mm: float) -> None:
        self.width, self.height, self.per_mm = width, height, per_mm
        self.shape = (round(height * per_mm), round(width * per_mm))
        rows, columns = np.indices(self.shape, dtype=np.float64)
        self.x, self.y = (columns + 0.5) / per_mm, (rows + 0.5) / per_mm

    def blur(self, a: Array, mm: float) -> Array:
        return np.asarray(gaussian_filter(a, mm * self.per_mm, mode="nearest"))


@dataclass
class Mark:
    grid: Grid
    amount: Array
    colour: Array
    shine: Array
    relief: Array
    keep: Array
    cavity: Array

    @property
    def layer(self) -> Layer:
        return self.amount, list(np.moveaxis(self.colour, -1, 0)), self.shine


def noise(u: Array, v: Array | float, seed: int, octaves: int = 1) -> Array:
    """Smooth noise, about -2..2, one bump a unit; each octave is half as large and as strong."""
    total, weight = np.zeros(np.broadcast(u, v).shape), 0.0
    for k in range(octaves):
        lattice = np.random.default_rng((seed, k)).normal(size=(64, 64))
        at = np.stack(np.broadcast_arrays(np.asarray(v) * 2.0**k, u * 2.0**k)) % 64
        total += 0.5**k * map_coordinates(lattice, at, order=3, mode="grid-wrap")
        weight += 0.25**k
    return np.asarray(total * 1.25 / np.sqrt(weight))


def ramp(a: Array, low: Array | float = 0.0, high: Array | float = 1.0) -> Array:
    t = np.clip((a - low) / (np.asarray(high) - low), 0, 1)
    return np.asarray(t * t * (3 - 2 * t))


def cells(u: Array, v: Array, seed: int) -> tuple[Array, Array, Array]:
    """Uneven cells of size 1: way to the centre, way to the border, a number of its own (0..1)."""
    rng = np.random.default_rng(seed)
    low = np.floor([u.min() - 2, v.min() - 2])
    size = np.ceil([u.max() + 2, v.max() + 2]) - low
    corner = np.stack(np.meshgrid(np.arange(size[0]), np.arange(size[1])), -1).reshape(-1, 2) + low
    spots = corner + rng.uniform(0, 1, corner.shape)
    far, who = cKDTree(spots).query(np.stack([u, v], -1), k=2, workers=8)
    return far[..., 0], (far[..., 1] - far[..., 0]) / 2, rng.uniform(size=len(spots))[who[..., 0]]


@dataclass
class Line:
    """Every texel seen from a line on the skin."""

    along: Array  # mm from the start
    way: Array  # 0 at the start, 1 at the end
    across: Array  # mm beside the line, with a sign


def line(grid: Grid, points: Points, seed: int, wander: float = 0.6) -> Line:
    knots = np.asarray(points, dtype=np.float64)
    chord = np.concatenate([[0], np.cumsum(np.hypot(*np.diff(knots, axis=0).T))])
    s = np.arange(0, chord[-1], 0.08)
    spot = CubicSpline(chord, knots)(s)
    ahead = np.gradient(spot, axis=0)
    ahead /= np.hypot(*ahead.T)[:, None]
    side = np.stack([-ahead[:, 1], ahead[:, 0]], -1)
    spot += side * (wander * noise(s / 9, 0.5, seed, 4))[:, None]
    ahead = np.asarray(gaussian_filter(np.gradient(spot, axis=0), (6, 0)))
    ahead /= np.hypot(*ahead.T)[:, None]
    far, i = cKDTree(spot).query(np.stack([grid.x, grid.y], -1), workers=8)
    dx, dy = grid.x - spot[i, 0], grid.y - spot[i, 1]
    sign = np.where(ahead[i, 0] * dy - ahead[i, 1] * dx >= 0, 1.0, -1.0)
    step = np.clip(dx * ahead[i, 0] + dy * ahead[i, 1], -0.1, 0.1)
    along = np.clip(s[i] + step, 0, s[-1])
    return Line(along, along / s[-1], far * sign)


def inside(
    at: Line, half: Array, seed: int, soft: tuple[float, float], rough: float = 0.3
) -> Array:
    """0..1 inside a band; each side has its own width, and how soft the edge is changes too."""
    left, right = (noise(at.along / 8, k + 0.5, seed, 3) for k in (0, 9))
    wide = half * np.clip(1 + rough * np.where(at.across > 0, left, right), 0.05, 3)
    wide = wide * (1 + 0.35 * rough * noise(at.along / 2.2, at.across / 2.2, seed + 1, 2))
    blur = soft[0] + (soft[1] - soft[0]) * ramp(noise(at.along / 7, at.across / 9, seed + 2), -1, 1)
    return ramp((wide - np.abs(at.across)) / blur + 0.5)


def stack(layers: Sequence[Layer]) -> tuple[Array, Array, Array]:
    """Layers (amount, change in Lab, change in roughness), the lowest first, as one."""
    shape = layers[0][0].shape
    bare, lab, shine = np.ones(shape), np.zeros((*shape, 3)), np.zeros(shape)
    for amount, tint, gloss in layers:
        rest = 1 - amount
        for c in range(3):
            lab[..., c] = lab[..., c] * rest + amount * tint[c]
        shine, bare = shine * rest + amount * gloss, bare * rest
    whole = np.maximum(1 - bare, 1e-6)
    return 1 - bare, lab / whole[..., None], shine / whole


def mark(
    grid: Grid,
    layers: Sequence[Layer],
    relief: Array | float = 0.0,
    keep: Array | float = 1.0,
    cavity: Array | float = 0.0,
) -> Mark:
    a, b, c = (
        np.array(np.broadcast_to(v, grid.shape), dtype=np.float64) for v in (relief, keep, cavity)
    )
    return Mark(grid, *stack(layers), a, np.clip(b, 0, 1), np.clip(c, 0, 1))


def over(low: Mark, top: Mark) -> Mark:
    cavity = np.maximum(low.cavity, top.cavity)
    both = [low.layer, top.layer]
    return mark(low.grid, both, low.relief + top.relief, low.keep * top.keep, cavity)


# ---------------------------------------------------------------- scars

# age: the scar itself, the skin round it, how wide that goes (mm), how strong, change of roughness
AGES: dict[str, tuple[Lab, Lab, float, float, float]] = {
    "fresh": ((-13, 19, 5), (-5, 11, 2), 3.0, 0.75, -0.13),
    "healing": ((-1, 11, -2), (-2, 6, 0), 2.2, 0.55, -0.14),
    "old": ((6.5, -4, -4.5), (-3, 1.5, 3), 1.6, 0.4, -0.13),
}


def tissue(
    grid: Grid,
    at: Line,
    half: Array,
    seed: int,
    age: str,
    height: Array | float,
    pull: float = 0.03,
    soft: tuple[float, float] = (0.25, 1.1),
) -> Mark:
    """The body of a scar along a line: smooth tissue, no pores, and skin that is drawn to it."""
    body = inside(at, half, seed, soft)
    own, near, reach, much, gloss = AGES[age]
    beyond = np.maximum(np.abs(at.across) - half, 0)
    # The skin round it: uneven, stronger on one side, gone in places.
    uneven = ramp(noise(grid.x / 6, grid.y / 6, seed + 3, 3), -1.2, 1.4)
    glow = much * np.exp(-((beyond / (reach * (0.5 + uneven))) ** 2)) * uneven * ramp(half, 0, 0.5)
    patch = noise(at.along / 2.6, at.across / 1.2, seed + 4, 3)
    tint = [own[0] + 2.2 * patch, own[1] - 2.4 * patch, own[2] - 0.8 * patch]
    # Fine lines in the skin that run to the scar, and fine folds along the tissue itself.
    fade = np.exp(-((beyond / 4.5) ** 2)) * ramp(half, 0, 0.8) * (0.4 + uneven)
    drift = 0.5 * noise(grid.x / 3, grid.y / 3, seed + 5)
    lines = noise(at.along / 0.75 + drift, at.across / 7, seed + 6, 2)
    folds = noise(at.across / 0.45, at.along / 5, seed + 7, 2)
    dome = np.sqrt(np.clip(1 - (at.across / (half * 1.15 + 0.05)) ** 2, 0, 1))
    tall = height * dome * (1 + 0.22 * noise(at.along / 5, at.across / 4, seed + 8, 2))
    relief = grid.blur(tall * ramp(body), 0.25) + body * 0.012 * folds
    relief = relief - pull * (1 - body) * fade * np.abs(lines) ** 0.8
    layers: list[Layer] = [
        (glow, near, 0.0),
        (body * (0.86 + 0.07 * patch), tint, gloss * (1 + 0.2 * patch)),
    ]
    return mark(grid, layers, relief, 1 - body * (0.9 + 0.1 * patch))


def scar(
    grid: Grid,
    points: Points,
    seed: int,
    age: str = "old",
    width: float = 3.0,
    height: float = -0.06,
    pull: float = 0.03,
) -> Mark:
    """One cut that healed. height below 0 is sunken, about 0 flat, above 0 raised."""
    at = line(grid, points, seed)
    ends = np.clip(np.sin(np.pi * at.way), 0, 1) ** 0.55
    uneven = np.clip(0.8 + 0.38 * noise(at.along / 11, 0.3, seed + 20, 2), 0.25, 2)
    return tissue(grid, at, width / 2 * ends * uneven, seed, age, height, pull)


def stitched(grid: Grid, points: Points, seed: int, age: str = "old") -> Mark:
    """A thin line, and small dents where the thread went in; the thread itself is long gone."""
    rng = np.random.default_rng(seed)
    at = line(grid, points, seed, 0.35)
    half = 0.35 + 0.4 * ramp(noise(at.along / 8, 0.2, seed + 21, 2), -1, 1.6)
    half = half * ramp(at.way * (1 - at.way), 0, 0.02)
    out = tissue(grid, at, half, seed, age, -0.05, 0.02, (0.2, 0.7))
    dots, draw = np.zeros(grid.shape), np.zeros(grid.shape)
    spot = 2.5
    while spot < float(at.along.max()) - 2:
        for side in (-1, 1):
            if rng.random() < 0.12:
                continue
            s, d = spot + rng.normal(0, 0.45), side * rng.uniform(2.3, 3.9)
            size, strong = rng.uniform(0.28, 0.5), rng.uniform(0.45, 1)
            du, dv = (at.along - s) / size, (at.across - d) / (size * rng.uniform(1.1, 2.0))
            dots = np.maximum(dots, strong * np.exp(-((du**2 + dv**2) ** 1.3)))
            way = ramp(side * at.across, 0, 0.5) * ramp(abs(d) - side * at.across, 0, 0.8)
            groove = np.exp(-(((at.along - s - 0.1 * at.across) / 0.4) ** 2))
            draw += rng.uniform(0.2, 1) * way * groove
        spot += rng.uniform(4.2, 7.2)
    own, _, _, _, gloss = AGES[age]
    layers = [out.layer, (0.7 * dots, own, gloss), (0.16 * draw, own, 0.0)]
    # The two sides do not quite meet: a small step over the line.
    step = 0.05 * np.tanh(at.across / 0.4) * np.exp(-((at.across / 2.5) ** 2))
    relief = out.relief + step - 0.11 * dots - 0.03 * draw
    return mark(grid, layers, relief, out.keep * (1 - 0.9 * dots), 0.35 * dots)


def claw(grid: Grid, seed: int, age: str = "healing", depth: float = 0.55) -> Mark:
    """Three strokes of one paw: not alike, deep in the middle, thin at both ends."""
    rng = np.random.default_rng(seed)
    out = mark(grid, [(np.zeros(grid.shape), (0, 0, 0), 0.0)])
    strokes = [(0.24, 0.10, 0.80, 0.8), (0.47, 0.05, 0.95, 1.0), (0.72, 0.22, 0.84, 0.6)]
    for k, (y, start, end, size) in enumerate(strokes):
        bend, own = 0.09 + rng.uniform(-0.03, 0.03), seed + 31 * k
        points = [
            (
                grid.width * (start + t * (end - start)),
                grid.height * (y - 0.34 * (t - 0.5) + bend * t * t),
            )
            for t in (0, 0.33, 0.7, 1)
        ]
        at = line(grid, points, own, 0.35)
        shape = np.clip(at.way / 0.42, 0, 1) ** 0.9 * np.clip((1 - at.way) / 0.58, 0, 1) ** 1.3
        torn = np.clip(0.95 + 0.25 * noise(at.along / 9, 0.4, own + 1, 3), 0.1, 2)
        skips = noise(at.along / 5, 0.1, own + 2, 2) + 2.6 * np.abs(at.way - 0.45)
        half = 1.7 * size * shape * torn * (1 - ramp(skips, 1.9, 3.0))
        one = tissue(grid, at, half, own + 3, age, -depth * size * shape, 0.035, (0.2, 1.0))
        lip = np.exp(-(((np.abs(at.across) - half * 1.25) / (0.35 + 0.3 * half)) ** 2))
        lip = lip * (1 + 0.5 * noise(at.along / 2.5, at.across / 3, own + 4, 2))
        one.relief += 0.1 * size * lip * ramp(half, 0.2, 1.2)
        out = over(out, one)
    return out


def burn(grid: Grid, seed: int, age: str = "healing", ridge: float = 0.45) -> Mark:
    """Smooth, tight patches between cords of thick skin, inside a rim that runs in and out."""
    x, y = grid.x, grid.y
    px, py = (a + 3.5 * noise(x / 9, y / 9, seed + k, 3) for k, a in ((1, x), (2, y)))
    far = np.hypot(x / grid.width - 0.5, y / grid.height - 0.5) / 0.36
    field = 1.0 - far + 0.17 * noise(x / 15, y / 15, seed + 3, 3) + 0.03 * noise(x, y, seed + 11, 2)
    body = ramp(field / (0.1 + 0.45 * ramp(noise(x / 10, y / 10, seed + 4), -1, 1)))
    rim = np.exp(-(((field - 0.02) / 0.1) ** 2)) * ramp(noise(x / 7, y / 7, seed + 5, 2), -1, 1)
    thick = ramp(noise(px / 13, py / 13, seed + 7, 2), -1.3, 0.8)
    _, gap, own_cell = cells(px / 3.6 + py / 14, py / 7.5, seed + 6)
    cords = 1 - ramp(gap, 0.02, 0.2 + 0.25 * own_cell)
    _, gap, _ = cells(px / 1.5, py / 2.6 + px / 9, seed + 8)
    webs = 1 - ramp(gap, 0.0, 0.3)
    tall = cords * thick * (0.75 + 0.25 * noise(x / 4, y / 4, seed + 12, 2))
    own = AGES[age][0]
    pale = noise(x / 5, y / 5, seed + 9, 3)
    brown = ramp(noise(x / 8, y / 8, seed + 10, 3), 0.3, 1.8)
    tint = [
        0.7 * own[0] + 1.5 * pale + 4 * tall - 4 * (1 - cords) * thick - 4 * brown,
        0.7 * own[1] - 1.6 * pale - 2 * tall + 5 * (1 - cords) * thick,
        0.7 * own[2] - 0.6 * pale + 2 * brown,
    ]
    relief = body * (ridge * tall + 0.06 * webs - 0.1)
    layers: list[Layer] = [(0.5 * rim, (-6, 3, 4), 0.0), (0.85 * body, tint, 0.07 * thick - 0.17)]
    return mark(grid, layers, grid.blur(relief, 0.32), 1 - 0.95 * body)


# ---------------------------------------------------------------- small marks


def blob(
    grid: Grid, size: float, seed: int, rough: float = 0.2, at: tuple[float, float] = (0.5, 0.5)
) -> Array:
    """1 in the middle, 0 at an uneven border `size` mm across, below 0 beyond it."""
    dx, dy = grid.x - at[0] * grid.width, grid.y - at[1] * grid.height
    turn = np.random.default_rng(seed).uniform(0, np.pi)
    a, b = dx * np.cos(turn) + dy * np.sin(turn), dy * np.cos(turn) - dx * np.sin(turn)
    far = np.hypot(a * 0.9, b * 1.12) / (size / 2)
    return np.asarray(
        1 - far * (1 + rough * noise(dx / size * 1.3 + 9, dy / size * 1.3 + 9, seed, 2))
    )


def mole(grid: Grid, seed: int, size: float = 3.6, height: float = 0.0) -> Mark:
    x, y = grid.x, grid.y
    field = blob(grid, size, seed, 0.13)
    body = ramp(field / (0.12 + 0.35 * ramp(noise(x / 2, y / 2, seed + 1), -1, 1)))
    net = noise(x / 0.45, y / 0.45, seed + 2, 2)
    deep = ramp(noise(x / 1.5, y / 1.5, seed + 3, 2), -1, 1.5)
    if height == 0:
        tint = [-12 - 9 * deep + 2.0 * net, 3 + 2 * deep, 5 - 3 * deep]
        return mark(grid, [(body * (0.78 + 0.1 * net), tint, 0.0)], 0.015 * body, 0.9)
    dome = np.sqrt(np.clip(1 - (1 - np.clip(field + 0.03, 0, 1)) ** 2.4, 0, 1))
    lumps, gap, _ = cells(x / 0.62, y / 0.62, seed + 4)
    relief = grid.blur(height * dome * (1 + 0.08 * noise(x, y, seed + 5)), 0.1)
    relief = relief + 0.04 * dome * ramp(gap, 0, 0.35) * (1 - 0.4 * lumps)
    foot = np.exp(-((field / 0.16) ** 2)) * ramp(noise(x / 2, y / 2, seed + 6), -1, 1)
    layers: list[Layer] = [
        (0.35 * ramp(field, -0.5, 0.3), (-3, 5, 1), 0.0),
        (0.9 * body, [-9 - 5 * deep + 1.5 * net, 6 - 2 * deep, 4 + deep], -0.05),
    ]
    return mark(grid, layers, relief, 1 - body, 0.4 * foot)


def pimple(grid: Grid, seed: int, size: float = 3.4) -> Mark:
    field = blob(grid, size, seed, 0.1)
    glow = np.exp(-3 * np.clip(0.75 - blob(grid, size * 2.9, seed + 1, 0.16), 0, 9) ** 2)
    dome = np.exp(-1.6 * np.clip(1 - field, 0, 9) ** 2)
    head = blob(grid, 1.15, seed + 2, 0.2, (0.5 + 0.35 / grid.width, 0.5 - 0.3 / grid.height))
    fine = noise(grid.x / 1.4, grid.y / 1.4, seed + 3, 3)
    layers: list[Layer] = [
        (glow * np.clip(0.5 + 0.12 * fine, 0, 1), (-5, 13, 3), 0.0),
        (0.75 * ramp(dome, 0.2, 0.95), (-6, 20 + 2 * fine, 5), -0.11),
        (0.75 * ramp(head, -0.3, 0.8), (11, -7, 8), -0.05),
    ]
    relief = 0.55 * dome + 0.1 * np.sqrt(np.clip(head, 0, 1))
    return mark(grid, layers, relief, 1 - 0.85 * ramp(dome, 0.2, 0.9))


def scratch(grid: Grid, seed: int) -> Mark:
    """A thorn or a nail: one line that breaks up, beads of dried blood, two hairlines beside it."""
    layers: list[Layer] = []
    relief, keep = np.zeros(grid.shape), np.ones(grid.shape)
    strokes = [(0.45, 0.1, 0.92, 1.0), (0.6, 0.3, 0.8, 0.5), (0.3, 0.45, 0.72, 0.35)]
    for k, (y, start, end, strong) in enumerate(strokes):
        points = [
            (grid.width * (start + t * (end - start)), grid.height * (y + 0.12 * t - 0.2 * t * t))
            for t in (0, 0.5, 1)
        ]
        own = seed + 50 * k
        at = line(grid, points, own, 0.25)
        force = np.clip(0.75 + 0.5 * noise(at.along / 3, 0.5, own + 1, 3), 0, 2)
        force = strong * force * ramp(at.way, 0, 0.25) * ramp(1 - at.way, 0, 0.35)
        cut = inside(at, 0.05 + 0.2 * force, own + 2, (0.1, 0.25), 0.4) * ramp(force, 0.08, 0.4)
        red = np.exp(-((at.across / (0.5 + 1.1 * force)) ** 2)) * ramp(force, 0, 0.6)
        grain = noise(at.along / 0.8, at.across / 0.3, own + 3, 3)
        crust = inside(at, 0.1 + 0.2 * force, own + 4, (0.12, 0.3), 0.5)
        crust = crust * ramp(0.8 * grain + 2.2 * force, 0.7, 1.9)
        layers += [
            (0.6 * red, (-3.0, 12.0, 3.0), 0.0),
            (0.7 * cut, (-9.0, 20.0, 7.0), 0.0),
            (0.92 * crust, (-27 + 4 * grain, 6 + 3 * grain, 0 + 2 * grain), 0.06),
        ]
        relief += 0.05 * red - 0.05 * cut * (1 - crust) + crust * (0.11 + 0.035 * grain)
        keep = keep * (1 - np.maximum(crust, cut * 0.7))
    return mark(grid, layers, relief, keep)


def bruise(grid: Grid, seed: int, size: float = 34.0) -> Mark:
    """Blood under the skin: no relief, no edge. Purple where new, green and yellow outside."""
    x, y = grid.x, grid.y
    core = blob(grid, size * 0.7, seed, 0.18, (0.45, 0.44))
    core += 0.16 * noise(x / 8, y / 8, seed + 1, 3)
    wide = blob(grid, size * 1.1, seed + 2, 0.16, (0.5, 0.53)) + 0.12 * noise(
        x / 9, y / 9, seed + 3, 3
    )
    yellow, green = ramp(wide, -0.25, 0.75), ramp(0.6 * wide + 0.4 * core, 0.0, 0.8)
    purple = ramp(core, -0.45, 0.95) * (0.72 + 0.12 * noise(x / 5, y / 5, seed + 4, 3))
    blue = ramp(noise(x / 9, y / 9, seed + 5, 2), 0, 1.6)
    spots, _, own = cells(x / 1.1, y / 1.1, seed + 6)
    specks = np.exp(-((spots / 0.22) ** 2)) * (own > 0.72) * ramp(core, -0.25, 0.4)
    return mark(
        grid,
        [
            (0.75 * yellow, (-2.0, -6.0, 9.0), 0.0),
            (0.5 * green, (-9.0, -9.0, 4.0), 0.0),
            (np.clip(purple, 0, 0.9), (-17 - 3 * blue, 3 - 7 * blue, -14 - 6 * blue), 0.0),
            (grid.blur(0.45 * specks, 0.12), (-15.0, 9.0, -5.0), 0.0),
        ],
    )


def cracked_lip(grid: Grid, seed: int, creases: Array) -> Mark:
    """Dry skin in thin scales that lift at their rims, and two splits along creases of the lip."""
    x, y = grid.x, grid.y
    warp = 0.25 * noise(x / 2.5, y / 2.5, seed, 2)
    _, gap, own = cells(x / 0.9 + warp, y / 1.7 + warp, seed + 1)
    dry = ramp(noise(x / 7, y / 6, seed + 2, 3), -0.6, 0.8)
    dry = ramp(dry - 0.7 * own, 0, 0.25)
    scale = ramp(gap, 0.0, 0.1) * dry
    lifted = np.exp(-(((gap - 0.05) / 0.05) ** 2)) * dry
    relief = 0.02 * scale + 0.025 * lifted
    layers: list[Layer] = [
        (0.45 * scale, (7.0, -7.0, -1.0), 0.17),
        (0.4 * lifted, (12.0, -9.0, 0.0), 0.2),
    ]
    for k, (px, top, end) in enumerate([(0.46, 0.2, 0.74), (0.68, 0.42, 0.86)]):
        points = [
            (grid.width * (px + dx), grid.height * v)
            for dx, v in ((0, top), (0.012, (top + end) / 2), (-0.004, end))
        ]
        at = line(grid, points, seed + 9 * k, 0.3)
        half = (0.34 - 0.12 * k) * ramp(at.way, 0, 0.3) * ramp(1 - at.way, 0, 0.5)
        cut = inside(at, half, seed + 11 * k, (0.1, 0.22), 0.5)
        red = np.exp(-((at.across / 1.1) ** 2)) * ramp(half, 0, 0.2)
        layers += [(0.5 * red, (-5.0, 11.0, 3.0), 0.0), (0.9 * cut, (-25.0, 12.0, 4.0), -0.18)]
        relief = relief * (1 - cut) - 0.22 * cut + 0.05 * red
    return mark(grid, layers, relief, 0.8, 0.25 * creases)


# ---------------------------------------------------------------- make-up and war paint


def eye_shadow(grid: Grid, seed: int, skin: Array, tint: Lab = (-20, 4, -10)) -> Mark:
    """Powder: densest at the lashes, gone at the fold, drawn out to the temple."""
    w, h = grid.width, grid.height
    points = [(0.08 * w, 0.8 * h), (0.32 * w, 0.62 * h), (0.6 * w, 0.62 * h), (0.93 * w, 0.76 * h)]
    at = line(grid, points, seed, 0.1)
    up = -at.across
    top = 5 + 7.5 * at.way**0.8 + 0.8 * noise(at.along / 9, 0.5, seed + 1, 2)
    body = ramp(1 - up / top) ** 1.2 * ramp(up, -0.5, 0.35)
    body *= ramp(at.way, 0.0, 0.3) * ramp(1 - at.way, 0.0, 0.16)
    brush = noise(at.along / 6, up / 1.6, seed + 2, 3)
    grain = noise(grid.x / 0.22, grid.y / 0.22, seed + 3, 2) + 14 * skin
    amount = np.clip(body * (0.85 + 0.09 * brush) + 0.1 * grain * np.sqrt(body), 0, 0.95)
    deep = 1.15 - 0.35 * ramp(up / top)
    return mark(grid, [(amount, [t * deep for t in tint], 0.05)], 0.0, 1 - 0.3 * amount)


def eye_line(grid: Grid, seed: int, skin: Array) -> Mark:
    """Wet black from a brush: hair-thin inside, a small wing outside, skipping in the pores."""
    w, h = grid.width, grid.height
    path = [(0.1, 0.72), (0.32, 0.52), (0.6, 0.52), (0.8, 0.62), (0.93, 0.42)]
    at = line(grid, [(w * a, h * b) for a, b in path], seed, 0.12)
    half = 0.14 + 0.55 * ramp(at.way, 0.05, 0.78) * (1 - ramp(at.way, 0.78, 1.0))
    half = half * ramp(at.way, 0, 0.06) * ramp(1 - at.way, 0, 0.03)
    ink = inside(at, half, seed + 1, (0.12, 0.35), 0.16)
    load = 0.93 + 0.07 * noise(at.along / 5, at.across / 0.5, seed + 2, 2) + 5 * skin
    amount = np.clip(ink * load, 0, 0.96)
    return mark(grid, [(amount, (-46, -15, -15), -0.12)], 0.012 * ink, 1 - 0.45 * ink)


def blush(grid: Grid, seed: int, skin: Array, tint: Lab = (-5, 13, 0)) -> Mark:
    x, y = grid.x / grid.width - 0.46, grid.y / grid.height - 0.54
    a, b = 0.88 * x - 0.47 * y, 0.88 * y + 0.47 * x
    far = np.hypot(a / np.where(a > 0, 0.44, 0.3), b / np.where(b > 0, 0.25, 0.33))
    body = np.exp(-1.2 * far**2) * (1 + 0.1 * noise(grid.x / 11, grid.y / 7, seed, 3))
    grain = 0.06 * noise(grid.x / 0.35, grid.y / 0.35, seed + 1) + 1.6 * skin
    amount = np.clip(0.8 * body + grain * np.sqrt(body), 0, 1)
    return mark(grid, [(amount, tint, 0.03)], 0.0, 1 - 0.15 * body)


def lipstick(grid: Grid, seed: int, lips: Array, creases: Array, tint: Lab = (-15, 25, 6)) -> Mark:
    """lips: mm inside the border of the lip. Colour gathers in the creases, wears off between."""
    x, y = grid.x, grid.y
    edge = lips + 0.13 * noise(x / 3, y / 3, seed, 3) - 0.1
    body = ramp(edge / (0.3 + 0.7 * ramp(noise(x / 5, y / 5, seed + 1), -1, 1)) + 0.4)
    worn = ramp(noise(x / 8, y / 4, seed + 2, 3) + 0.35 * lips, 0.4, 2.6)
    hold = 0.88 - 0.62 * worn * (1 - ramp(creases, 0.05, 0.6))
    hold = hold + 0.07 * noise(x / 0.5, y / 1.6, seed + 3, 2)
    bleed = ramp(noise(x / 0.45, y / 6, seed + 4), 1.2, 2.2) * ramp(lips, -1.1, 0) * (1 - body)
    amount = np.clip(np.maximum(body * hold, 0.4 * bleed), 0, 0.95)
    deep = 1 + 0.22 * creases
    layers: list[Layer] = [(amount, [t * deep for t in tint], -0.15 * hold)]
    return mark(grid, layers, 0.012 * amount, 1 - 0.3 * amount)


RED: Lab = (-19, 24, 14)
WHITE: Lab = (27, -14, -10)
BLACK: Lab = (-36, -14, -14)


def paint(
    grid: Grid,
    thick: Array,
    seed: int,
    skin: Array,
    tint: Lab,
    bend: Array | None = None,
    grain: float = 1.0,
) -> Mark:
    """Clay or soot in grease. thick: 1 covers well. A thin coat takes only the tops of the skin;
    where the skin bends (0..1) the dry coat breaks into plates and some fall off."""
    x, y = grid.x, grid.y
    tops = 11 * (skin - grid.blur(skin, 0.6)) + 0.17 * noise(x / 0.5, y / 0.5, seed, 3)
    dry = ramp(thick, 0.0, 0.25) * (1.1 - 0.6 * np.clip(thick, 0, 1)) * grain
    cover = ramp(thick + tops * dry, 0.08, 0.7)
    if bend is not None:
        warp = 0.35 * noise(x / 1.4, y / 1.4, seed + 1, 2)
        _, gap, own = cells(x / 1.25 + warp, y / 0.95 + warp, seed + 2)
        split = np.clip(bend * (0.8 + 0.4 * noise(x / 4, y / 4, seed + 3, 2)), 0.01, 2)
        crack = (1 - ramp(gap, 0.01, 0.02 + 0.11 * split)) * ramp(split, 0.12, 0.5)
        lost = np.maximum(crack, ramp(0.55 * split - own, 0.0, 0.08))
        cover = cover * (1 - 0.93 * lost)
    full = np.clip(thick, 0, 1.4)
    amount = np.clip(cover * (0.42 + 0.55 * np.clip(thick, 0, 1)), 0, 0.96)
    layers: list[Layer] = [(amount, [t * (0.85 + 0.17 * full) for t in tint], 0.1 - 0.09 * full)]
    return mark(grid, layers, 0.045 * full * cover, 1 - 0.45 * amount)


def finger_stripe(
    grid: Grid,
    points: Points,
    seed: int,
    skin: Array,
    width: float = 16.0,
    fingers: int = 2,
    load: float = 1.25,
    tint: Lab = RED,
    bend: Array | None = None,
) -> Mark:
    """Fingers side by side: each pushes paint to its sides, leaves streaks and runs dry."""
    rng = np.random.default_rng(seed)
    at = line(grid, points, seed, 0.25)
    thick = np.zeros(grid.shape)
    each = width / fingers
    for k in range(fingers):
        hue = seed + 7 * k
        own = (at.across + width / 2) / each - k - 0.5  # -.5 .. .5 inside this finger
        own = own + 0.05 * noise(at.along / 14, k + 0.5, seed + 1, 2)
        start, end = rng.uniform(0.05, 0.1), 1 - rng.uniform(0.0, 0.16)
        tip = start - 0.05 * np.sqrt(np.clip(1 - (2 * own) ** 2, 0, 1))
        run = ramp(at.way, tip, tip + 0.025) * (1 - ramp(at.way, end - 0.09, end))
        streak = 0.2 * noise(own * each / 1.1, at.along / 45, hue + 2, 3)
        streak = streak + 0.12 * noise(own * each / 0.3, at.along / 16, hue + 3, 2)
        side = 0.5 * np.exp(-(((np.abs(own) - 0.45) / 0.06) ** 2))
        skip = 0.16 * noise(at.along / 5, own * 2, hue + 4, 3)
        left = load * rng.uniform(0.85, 1.1) * (1 - 0.72 * at.way**1.3)
        edge = ramp(0.53 - np.abs(own), 0, 0.05 + 0.05 * ramp(at.way))
        thick = np.maximum(thick, left * (0.62 + streak + side + skip) * edge * run)
    return paint(grid, thick, seed + 90, skin, tint, bend)


def smear(grid: Grid, seed: int, skin: Array, tint: Lab = BLACK) -> Mark:
    """Wiped with the side of the hand: a wet patch that is dragged out, thin and streaked."""
    w, h = grid.width, grid.height
    at = line(grid, [(0.12 * w, 0.42 * h), (0.45 * w, 0.44 * h), (0.93 * w, 0.62 * h)], seed, 0.4)
    half = 7.5 + 3 * at.way + 1.6 * noise(at.along / 10, at.across / 30, seed + 1, 3)
    ends = at.way + 0.12 * noise(at.across / 2.2, 0.5, seed + 2, 3)
    body = (
        ramp((half - np.abs(at.across)) / 5) * ramp(at.way, 0, 0.09) * (1 - ramp(ends, 0.5, 1.15))
    )
    drag = noise(at.across / 1.2, at.along / 40, seed + 3, 4)
    patch = noise(grid.x / 6, grid.y / 6, seed + 4, 3)
    wet = np.exp(-((at.way / 0.22) ** 2))
    thick = body * (0.5 + 0.5 * wet + 0.1 * drag + 0.08 * patch)
    return paint(grid, grid.blur(thick, 0.25), seed + 90, skin, tint, grain=0.4)


def handprint(grid: Grid, seed: int, skin: Array, tint: Lab = WHITE) -> Mark:
    """A hand, 180 mm. Only the pads touch: the hollow and the creases of the joints stay bare."""
    x, y = grid.x - grid.width * 0.54, grid.y - grid.height * 0.62
    rng = np.random.default_rng(seed)
    press = np.zeros(grid.shape)
    # pads: middle, half sizes, turn, force
    pads = [
        (-50.0, 16.0, 8.6, 15.0, -0.75, 0.95),
        (-65.0, -4.0, 8.6, 14.0, -0.55, 0.95),
        (-22.0, 30.0, 17.0, 30.0, -0.35, 0.9),  # ball of the thumb
        (25.0, 26.0, 15.0, 35.0, 0.12, 0.85),  # outer side of the palm
        (0.0, -13.0, 40.0, 11.0, 0.06, 0.8),  # below the fingers
        (2.0, 52.0, 26.0, 9.0, 0.0, 0.55),
        (2.0, 14.0, 24.0, 34.0, 0.0, 0.3),  # the hollow, hardly touched
    ]
    # fingers: root, turn (0 is up), length, half width
    for fx, fy, lean, length, half in (
        (-29, -22, -0.24, 68, 7.6),
        (-9, -29, -0.06, 78, 8.0),
        (11, -27, 0.08, 72, 7.7),
        (30, -17, 0.27, 56, 6.8),
    ):
        turn = lean + rng.normal(0, 0.03)
        for start, end, force in ((0.03, 0.36, 0.8), (0.385, 0.655, 0.78), (0.68, 1.0, 1.0)):
            mid, long = (start + end) / 2 * length, (end - start) / 2 * length
            wide, force = half * (0.9 + 0.1 * force), force * rng.uniform(0.85, 1.05)
            pads.append((fx + np.sin(turn) * mid, fy - np.cos(turn) * mid, wide, long, turn, force))
    # The outline of flesh is never an ellipse: bend the plane a little before the pads are set.
    x, y = (a + 0.9 * noise(x / 13, y / 13, seed + k, 3) for k, a in ((6, x), (7, y)))
    for cx, cy, a, b, turn, force in pads:
        u = (x - cx) * np.cos(turn) + (y - cy) * np.sin(turn)
        v = (y - cy) * np.cos(turn) - (x - cx) * np.sin(turn)
        edge = 1 - (np.abs(u / a) ** 2.8 + np.abs(v / b) ** 2.8) ** (1 / 2.8)
        press = np.maximum(press, force * np.clip(edge * min(a, b) / 4 + 0.25, 0, 1))
    press = grid.blur(press, 1.1)
    rim = ramp(press, 0.05, 0.28) * (1 - ramp(press, 0.28, 0.6))
    fold = y + 1 + 0.004 * np.abs(x + 10) * (x + 10) - 2 * noise(x / 14, 0.5, seed + 5, 2)
    folds = np.exp(-((fold / 1.1) ** 2)) * (np.abs(x) < 40)
    patch, slip = noise(x / 12, y / 12, seed + 1, 5), noise(x / 1.5, y / 3, seed + 2, 3)
    swirl = np.hypot(x * 1.1, y - 30) / 0.95 + 0.7 * noise(x / 9, y / 9, seed + 3, 2)
    thick = 0.42 + 0.3 * press + 0.26 * patch + 0.06 * slip + 0.25 * rim
    thick = (thick + 0.07 * np.sin(2 * np.pi * swirl)) * ramp(press, 0.05, 0.4)
    return paint(grid, thick * (1 - 0.7 * folds), seed + 90, skin, tint)


# ---------------------------------------------------------------- hair painted on the skin


@dataclass
class Coat:
    """One layer of hair, in mm; flow is the way of growth (0 to the right, pi/2 down)."""

    density: Field  # hairs a square mm at a place
    length: Field
    flow: Field
    width: float = 0.08
    bend: float = 0.02  # turn a mm along the hair
    spread: float = 0.15  # how much neighbours differ in direction
    clump: float = 0.0  # 0..1, tips that meet
    clump_size: float = 2.5
    cut: bool = False  # cut hairs keep a blunt end
    light: float = 0.0  # change of L of this layer
    most: float = 1.0  # highest value of density
    strong: float = 0.94  # how much a hair covers
    sunk: float = 0.0  # mm of blur: shaven hair is seen through the skin


def grow(grid: Grid, coat: Coat, seed: int) -> tuple[Array, Array, Array]:
    """Middle lines (hair, step, xy), the half width along them, and a number of its own a hair."""
    rng = np.random.default_rng(seed)
    room, pitch = 4.0, 1 / np.sqrt(coat.most)
    across = np.arange(-room, grid.width + room, pitch)
    down = np.arange(-room, grid.height + room, pitch)
    root = np.stack(np.meshgrid(across, down), -1).reshape(-1, 2)
    root += rng.uniform(-0.5, 0.5, root.shape) * pitch * 1.25
    root = root[rng.random(len(root)) * coat.most < coat.density(root[:, 0], root[:, 1])]
    n = len(root)
    long = coat.length(root[:, 0], root[:, 1]) * np.exp(rng.normal(0, 0.24, n))
    steps = int(np.ceil(long.max() * grid.per_mm * 2 / 0.9)) + 2
    turn = rng.normal(0, coat.spread, n)
    curl = rng.normal(0, coat.bend, n) + 0.4 * coat.bend
    spots, spot, t = np.empty((n, steps, 2)), root.copy(), np.linspace(0, 1, steps)
    for k in range(steps):
        spots[:, k] = spot
        way = coat.flow(spot[:, 0], spot[:, 1]) + turn + curl * long * t[k]
        spot = spot + (long / (steps - 1))[:, None] * np.stack([np.cos(way), np.sin(way)], -1)
    if coat.clump > 0 and n > 8:
        lead = rng.choice(n, max(1, int(grid.width * grid.height / coat.clump_size**2)))
        _, mine = cKDTree(root[lead]).query(root)
        gap = spots[lead[mine], -1] - spots[:, -1]
        near = np.exp(-((np.hypot(*gap.T) / (1.6 * coat.clump_size)) ** 2)) * rng.uniform(0.3, 1, n)
        spots += (coat.clump * near)[:, None, None] * gap[:, None] * (t**1.7)[None, :, None]
    taper = 1 - 0.25 * t if coat.cut else np.minimum(0.75 + 2 * t, 1) * (1 - 0.93 * t**2.2)
    half = coat.width / 2 * rng.uniform(0.7, 1.25, n)[:, None] * taper[None]
    return spots, half, rng.normal(size=n)


def lay(grid: Grid, spots: Array, half: Array, own: Array) -> tuple[Array, Array, Array]:
    """Draws the hairs at twice the size: cover, the number of the hair, the way along it."""
    per, rows, columns = grid.per_mm * 2, grid.shape[0] * 2, grid.shape[1] * 2
    ahead = np.gradient(spots, axis=1)
    ahead /= np.maximum(np.hypot(ahead[..., 0], ahead[..., 1]), 1e-9)[..., None]
    p, a, r = spots.reshape(-1, 2) * per, ahead.reshape(-1, 2), half.reshape(-1) * per
    count, steps = half.shape
    number, way = np.repeat(own, steps), np.tile(np.linspace(0, 1, steps), count)
    base, reach = np.floor(p), int(np.ceil(r.max() + 0.5))
    where, much, who = [], [], []
    for oy in range(-reach, reach + 1):
        for ox in range(-reach, reach + 1):
            tx, ty = base[:, 0] + ox, base[:, 1] + oy
            dx, dy = tx + 0.5 - p[:, 0], ty + 0.5 - p[:, 1]
            on = np.clip(dx * a[:, 0] + dy * a[:, 1], -0.6, 0.6)
            far = np.hypot(dx - on * a[:, 0], dy - on * a[:, 1])
            cover = np.clip(r + 0.5 - far, 0, 1) * np.minimum(1, 2 * r + 0.1)
            seen = (tx >= 0) & (ty >= 0) & (tx < columns) & (ty < rows)
            ok = np.flatnonzero((cover > 0.01) & seen)
            where.append((ty[ok] * columns + tx[ok]).astype(np.int64))
            much.append(cover[ok])
            who.append(ok)
    index, cover, source = np.concatenate(where), np.concatenate(much), np.concatenate(who)
    order = np.argsort(cover, kind="stable")  # the last write wins: the closest hair
    index, cover, source = index[order], cover[order], source[order]
    flat = np.zeros((3, rows * columns))
    flat[:, index] = np.stack([cover, cover * number[source], cover * way[source]])
    small = flat.reshape(3, rows // 2, 2, columns // 2, 2).mean((2, 4))
    whole = np.maximum(small[0], 1e-6)
    return small[0], small[1] / whole, small[2] / whole


def hair(
    grid: Grid,
    seed: int,
    coats: Sequence[Coat],
    colour: Lab = (24, 5, 8),
    tone: Lab = (-10, -5, -6),
    under: float = 0.6,
    on: Lab = SKIN,
) -> Mark:
    """Coats from the dense low one to the single hairs on top. colour: the Lab of the hair itself,
    on: the Lab of the skin it stands on (the picture holds the change between them);
    tone: the change of the skin where hair stands in it, wide, soft and without grain."""
    hue = [c - s for c, s in zip(colour, on, strict=True)]
    grown = [grow(grid, coat, seed + 13 * k) for k, coat in enumerate(coats)]
    pits = np.zeros(grid.shape)
    for spots, _, _ in grown:
        at = np.floor(spots[:, 0] * grid.per_mm).astype(np.int64)
        ok = (at >= 0).all(1) & (at[:, 0] < grid.shape[1]) & (at[:, 1] < grid.shape[0])
        np.add.at(pits, (at[ok, 1], at[ok, 0]), 1.0)
    pit = np.clip(grid.blur(pits, 0.07) * 2 * np.pi * (0.07 * grid.per_mm) ** 2, 0, 1)
    x, y = grid.x, grid.y
    crowd = sum((c.density(x, y) for c in coats), np.zeros(grid.shape)) / sum(c.most for c in coats)
    veil = under * grid.blur(np.clip(crowd, 0, 1), 1.6)
    veil = veil * np.clip(1 + 0.05 * noise(x / 12, y / 12, seed + 5, 2), 0, 1.3)
    fuzz = 0.8 * noise(x / 0.45, y / 0.45, seed + 6, 2)
    layers: list[Layer] = [(np.clip(veil, 0, 1), (tone[0] + fuzz, tone[1], tone[2]), 0.0)]
    relief, shadow, bare = -0.03 * pit, 0.45 * pit, np.ones(grid.shape)
    off = round(0.08 * grid.per_mm)
    for coat, (spots, half, own) in zip(coats, grown, strict=True):
        cover, number, way = lay(grid, spots, half, own)
        if coat.sunk:
            cover = grid.blur(cover, coat.sunk)
        cover = coat.strong * cover
        tint = [
            hue[0] + coat.light + 5.0 * number + 7 * way,
            hue[1] + 0.8 * number + 1.5 * way,
            hue[2] + 1.2 * number + 2.5 * way,
        ]
        layers.append((cover, tint, -0.06))
        relief = relief + cover * 0.45 * coat.width * (coat.sunk == 0)
        below = np.roll(grid.blur(cover, 0.09), (off, off), (0, 1))
        shadow = np.maximum(shadow, 0.6 * below) * (1 - cover)
        bare = bare * (1 - cover)
    return mark(grid, layers, relief, 1 - 0.8 * (1 - bare), shadow)


def even(value: float) -> Field:
    return lambda x, y: np.full(np.shape(x), value)


# ---------------------------------------------------------------- the sheet: skin, lips, light


def plain_skin(grid: Grid, seed: int, base: Lab = SKIN) -> tuple[Array, Array]:
    """A simple stand-in: pores and a net of fine lines (mm), and the Lab of the skin."""
    x, y = grid.x, grid.y
    warp = 0.25 * noise(x / 2, y / 2, seed, 2)
    far, _, own = cells(x / 0.8 + warp, y / 0.72 - warp, seed + 1)
    pores = np.exp(-((far / (0.13 + 0.14 * own)) ** 2)) * (0.25 + own)
    _, gap, _ = cells(x / 0.42 + warp, y / 0.36 + warp, seed + 2)
    relief = 0.014 * ramp(gap, 0, 0.3) - 0.03 * pores + 0.005 * noise(x / 1.6, y / 1.3, seed + 3, 2)
    warm, light = noise(x / 11, y / 11, seed + 4, 3), noise(x / 8, y / 8, seed + 5, 3)
    lab = np.stack(
        [
            base[0] + 0.6 * light - 1.6 * pores + 0.5 * ramp(gap, 0, 0.3),
            base[1] + 0.5 * warm + 0.6 * pores,
            base[2] - 0.2 * warm + 0.3 * light + 0.8 * pores,
        ],
        -1,
    )
    return relief, lab


def lips_ground(grid: Grid, seed: int, close: bool = False) -> tuple[Array, Array, Array, Array]:
    """Stand-in lips: relief, Lab, mm inside the border, creases (0..1)."""
    x, y = grid.x, grid.y
    lean = 0.018 * (x - grid.width / 2) * (y - grid.height * 0.44) / 2 + 0.25 * noise(
        x / 5, y / 6, seed
    )
    creases = np.zeros(grid.shape)
    for k, size in enumerate((1.6, 0.95, 0.6)):
        one = np.clip(1 - np.abs(noise((x - lean) / size, y / 45, seed + 4 + k)) * 3.4, 0, 1)
        creases = np.maximum(
            creases, one * (1 - 0.25 * k) * ramp(noise(x / 2, y / 4, seed + 9 + k), -1, 1)
        )
    skin, lab = plain_skin(grid, seed + 3)
    if close:
        lips, mouth = np.full(grid.shape, 4.0), np.zeros(grid.shape)
        bulge = -0.012 * (y - grid.height * 0.45) ** 2
    else:
        u, v = (x / grid.width - 0.5) / 0.45, y - 0.44 * grid.height
        side = np.clip(1 - u**2, 0, 1)
        middle = 0.9 * np.exp(-((u / 0.16) ** 2)) - 0.5 * np.exp(-(((np.abs(u) - 0.4) / 0.3) ** 2))
        top = 6.6 * side**0.8 * (1 - 0.2 * np.exp(-((u / 0.1) ** 2)))
        end = 9.0 * side**0.62
        lips = np.where(v < middle, v - middle + top, end - (v - middle)) * np.where(
            side > 0, 1, -1
        )
        lips = np.where(side > 0, lips, -3.0)
        mouth = np.exp(-(((v - middle) / 0.4) ** 2)) * ramp(side, 0, 0.1)
        bulge = 2.0 * np.sqrt(np.clip(lips, 0, 4) / 4) * side**0.3 - 1.6 * mouth
        bulge = grid.blur(bulge, 0.7)
    on = ramp(lips, -0.5, 0.7)
    relief = skin * (1 - 0.8 * on) + bulge - 0.09 * grid.blur(creases, 0.08) * on
    for c, change in enumerate((-6, 9, -2)):
        lab[..., c] += on * change
    lab[..., 0] -= 26 * mouth
    return relief, lab, lips, creases * on


def to_linear(lab: Array) -> Array:
    f = (lab[..., 0] + 16) / 116
    xyz = np.stack([f + lab[..., 1] / 500, f, f - lab[..., 2] / 200], -1)
    xyz = np.where(xyz > 6 / 29, xyz**3, (xyz - 4 / 29) * 3 * (6 / 29) ** 2)
    xyz = xyz * [0.9505, 1.0, 1.089]
    turn = [[3.2406, -1.5372, -0.4986], [-0.9689, 1.8758, 0.0415], [0.0557, -0.2040, 1.0570]]
    return np.asarray(np.clip(xyz @ np.asarray(turn).T, 0, None))


def picture(light: Array) -> Image.Image:
    c = np.clip(light, 0, 1)
    c = np.where(c > 0.0031308, 1.055 * c ** (1 / 2.4) - 0.055, 12.92 * c)
    return Image.fromarray((c * 255 + 0.5).astype(np.uint8))


def lit(grid: Grid, lab: Array, rough: Array, relief: Array, cavity: Array) -> Image.Image:
    """One lamp from the left, 37 degrees high, soft fill light, one GGX shine; the patch is bent a
    little, so that the shine runs over it. Nothing is painted into the colour."""
    down, right = np.gradient(relief * grid.per_mm)
    right = right - 0.22 * (grid.x / grid.width * 2 - 1)
    normal = np.stack([-right, -down, np.ones(grid.shape)], -1)
    normal /= np.linalg.norm(normal, axis=-1, keepdims=True)
    lamp = np.array([-0.72, -0.36, 0.6])
    lamp /= np.linalg.norm(lamp)
    half = lamp + np.array([0.0, 0.0, 1.0])
    half /= np.linalg.norm(half)
    nl, nh, nv = np.clip(normal @ lamp, 0, 1), normal @ half, normal[..., 2]
    a = np.clip(rough, 0.12, 1) ** 2
    spread = a**2 / (np.pi * (nh**2 * (a**2 - 1) + 1) ** 2)
    k = a / 2
    vis = 1 / (4 * (nl * (1 - k) + k) * (nv * (1 - k) + k))
    power = 0.68 / lamp[2]
    fresnel = 0.028 + 0.972 * (1 - float(half[2])) ** 5
    shine = np.pi * power * nl * spread * vis * fresnel * (1 - 0.6 * cavity)
    diffuse = to_linear(lab) * (0.32 * (1 - 0.8 * cavity) + power * nl)[..., None]
    return picture(diffuse + shine[..., None])


@dataclass
class Tile:
    name: str
    mark: Mark
    skin: Array
    lab: Array
    ruler: int = 10
    beside: Image.Image | None = None
    shrink: int = 1


def draw(tile: Tile) -> Image.Image:
    m, font = tile.mark, ImageFont.load_default(15)
    lab = tile.lab + m.amount[..., None] * m.colour
    soft = tile.mark.grid.blur(tile.skin, 0.5)
    relief = soft + (tile.skin - soft) * m.keep + m.relief
    views = [
        lit(m.grid, lab, ROUGH + m.amount * m.shine, relief, m.cavity),
        picture(to_linear(lab)),
    ]
    if tile.shrink > 1:
        views = [v.reduce(tile.shrink) for v in views]
    if tile.beside is not None:
        views.append(tile.beside)
    out = Image.new(
        "RGB", (sum(v.width + 3 for v in views), max(v.height for v in views) + 22), (30, 30, 32)
    )
    x, pen = 0, ImageDraw.Draw(out)
    for v in views:
        out.paste(v, (x, 22))
        x += v.width + 3
    long = tile.ruler * m.grid.per_mm / tile.shrink
    bottom = 22 + views[0].height - 8
    pen.line([(8, bottom), (8 + long, bottom)], (255, 255, 255), 3)
    pen.text((12 + long, bottom - 12), f"{tile.ruler} mm", (255, 255, 255), font)
    pen.text((4, 2), tile.name, (225, 225, 225), font)
    return out


def concept(name: str, box: tuple[int, int, int, int], height: int) -> Image.Image | None:
    """A crop of our own approved picture, only to compare with."""
    path = CONCEPT / name
    if not path.exists():
        return None
    crop = Image.open(path).convert("RGB").crop(box)
    return crop.resize((round(crop.width * height / crop.height), height), Image.Resampling.BICUBIC)


def on_skin(
    name: str,
    size: tuple[float, float, float],
    seed: int,
    make: Callable[[Grid, Array], Mark],
    base: Lab = SKIN,
) -> Tile:
    grid = Grid(*size)
    skin, lab = plain_skin(grid, seed + 1000, base)
    return Tile(name, make(grid, skin), skin, lab, 5 if grid.per_mm >= 10 else 10)


def scar_tiles() -> list[Tile]:
    cut = [(8.0, 22.0), (28.0, 14.0), (48.0, 17.0), (66.0, 11.0)]
    size = (74.0, 32.0, 5.0)

    def cuts(name: str, seed: int, **settings: Any) -> Tile:
        rng = np.random.default_rng(seed)
        way = [(x, 16 + rng.uniform(-5, 5)) for x in (8.0, 30.0, 50.0, rng.uniform(58, 68))]
        return on_skin(name, size, seed, lambda g, _: scar(g, way, seed, **settings))

    return [
        cuts("scar, fresh", 11, age="fresh", width=2.2, height=0.06, pull=0.02),
        cuts("scar, healing", 12, age="healing", width=2.6, height=0.05),
        cuts("scar, old and flat", 13, age="old", width=3.4, height=-0.04, pull=0.045),
        cuts("scar, raised", 14, age="healing", width=5.0, height=0.9, pull=0.05),
        cuts("scar, sunken", 15, age="old", width=4.2, height=-0.6, pull=0.05),
        on_skin("scar, stitched, healing", size, 16, lambda g, _: stitched(g, cut, 16, "healing")),
        on_skin("scar, stitched, old", size, 17, lambda g, _: stitched(g, cut, 17)),
        on_skin("claw, healing", (74, 50, 5), 18, lambda g, _: claw(g, 18)),
        on_skin("claw, old", (74, 50, 5), 19, lambda g, _: claw(g, 19, "old", 0.4)),
        on_skin("burn, healing", (66, 50, 5), 20, lambda g, _: burn(g, 20)),
        on_skin("burn, old", (66, 50, 5), 21, lambda g, _: burn(g, 21, "old", 0.35)),
    ]


def small_tiles() -> list[Tile]:
    size = (20.0, 15.0, 10.0)
    near = Grid(26, 16, 10)
    skin, lab, _, creases = lips_ground(near, 36, close=True)
    return [
        on_skin("mole, flat", size, 31, lambda g, _: mole(g, 31)),
        on_skin("mole, raised", size, 32, lambda g, _: mole(g, 37, 4.0, 0.9)),
        on_skin("pimple", size, 33, lambda g, _: pimple(g, 33)),
        on_skin("scratch with scab", (34, 15, 10), 34, lambda g, _: scratch(g, 34)),
        Tile("cracked lip", cracked_lip(near, 36, creases), skin, lab, 5),
        on_skin("bruise", (56, 40, 5), 35, lambda g, _: bruise(g, 35)),
    ]


def paint_tiles() -> list[Tile]:
    mouth = Grid(60, 26, 8)
    skin, lab, lips, creases = lips_ground(mouth, 44)

    def stripe(grid: Grid, ground: Array) -> Mark:
        points = [(4.0, 20.0), (28.0, 15.0), (56.0, 17.0), (80.0, 12.0)]
        where = noise(grid.y / 14, 0.5, 47, 2)
        bend = np.exp(-(((grid.x - 40 - 3 * where) / 6) ** 2))
        bend += 0.8 * np.exp(-(((grid.x - 58 - 3 * where) / 4) ** 2))
        return finger_stripe(grid, points, 45, ground, bend=bend)

    hand = on_skin("handprint, half the scale", (176, 180, 5), 48, lambda g, s: handprint(g, 48, s))
    hand.shrink = 2
    return [
        on_skin("shadow of the lid", (44, 20, 8), 41, lambda g, s: eye_shadow(g, 41, s)),
        on_skin("line of the lid", (44, 16, 8), 42, lambda g, s: eye_line(g, 42, s)),
        Tile("lip colour", lipstick(mouth, 44, lips, creases), skin, lab),
        on_skin("blush", (64, 44, 5), 43, lambda g, s: blush(g, 43, s)),
        on_skin("war paint, two fingers, broken where the skin bends", (84, 34, 5), 45, stripe),
        on_skin("war paint, smear", (84, 34, 5), 46, lambda g, s: smear(g, 46, s)),
        hand,
    ]


def hair_tiles() -> list[Tile]:
    head, left = (
        "Parts/Human-Male-Common-Head-Front-v2.png",
        "Parts/Human-Male-Common-Head-Left-v2.png",
    )
    man = "Human-Male-09-Common-v1.png"

    def tile(
        name: str,
        size: tuple[float, float, float],
        seed: int,
        coats: Callable[[Grid], list[Coat]],
        crop: tuple[str, tuple[int, int, int, int]] | None = None,
        base: Lab = SKIN,
        **settings: Any,
    ) -> Tile:
        out = on_skin(
            name, size, seed, lambda g, _: hair(g, seed, coats(g), on=base, **settings), base
        )
        if crop:
            out.beside = concept(*crop, out.mark.grid.shape[0])
        return out

    def edge(seed: int, at: float, soft: float, jag: float) -> Field:
        """0 left of an uneven line at x = at, 1 right of it; soft and jag in mm."""

        def inner(x: Array, y: Array) -> Array:
            away = (
                x - at + jag * noise(y / 17, x / 40, seed, 3) + 0.25 * jag * noise(x, y, seed + 1)
            )
            return ramp(away / soft + 0.5)

        return inner

    def shaven(seed: int, at: float, soft: float, many: float, way: float) -> list[Coat]:
        border = edge(seed, at, soft, 5.0)

        def crowd(x: Array, y: Array) -> Array:
            return (
                many
                * border(x, y)
                * np.clip(0.9 + 0.08 * noise(x / 14, y / 14, seed + 2, 2), 0, 1.2)
            )

        def flow(x: Array, y: Array) -> Array:
            return way + 0.4 * noise(x / 16, y / 16, seed + 3)

        return [
            Coat(crowd, even(0.28), flow, 0.09, most=many * 1.3, cut=True, strong=0.2, sunk=0.1)
        ]

    def beard(grid: Grid) -> list[Coat]:
        border = edge(63, 9.0, 13.0, 2.5)

        def flow(x: Array, y: Array) -> Array:
            return 1.35 + 0.2 * noise(x / 11, y / 11, 64, 2)

        def patchy(x: Array, y: Array) -> Array:
            return border(x, y) * np.clip(0.9 + 0.2 * noise(x / 6, y / 6, 65, 3), 0.05, 1.3)

        def long(x: Array, y: Array) -> Array:
            return 1.4 + 2.8 * border(x, y)

        return [
            Coat(
                lambda x, y: 1.8 * patchy(x, y),
                long,
                flow,
                0.1,
                0.05,
                0.45,
                0.25,
                2.2,
                True,
                -4,
                2.3,
            ),
            Coat(
                lambda x, y: 1.0 * patchy(x, y),
                long,
                flow,
                0.11,
                0.06,
                0.45,
                0.45,
                2.6,
                True,
                2,
                1.3,
            ),
            Coat(
                lambda x, y: 0.3 * border(x, y) + 0.02,
                long,
                flow,
                0.1,
                0.07,
                0.6,
                0,
                2,
                True,
                15,
                0.4,
            ),
        ]

    def scalp(grid: Grid) -> list[Coat]:
        line_, band = edge(66, 14.0, 12.0, 2.0), edge(66, 8.0, 14.0, 2.0)

        def flow(x: Array, y: Array) -> Array:
            return 2.5 + 0.35 * noise(x / 14, y / 14, 68, 2)

        return [
            Coat(
                lambda x, y: 2.2 * line_(x, y),
                even(2.0),
                flow,
                0.08,
                0.03,
                0.2,
                0.2,
                2,
                True,
                -4,
                2.2,
            ),
            Coat(
                lambda x, y: 1.2 * line_(x, y),
                even(2.6),
                flow,
                0.09,
                0.04,
                0.25,
                0.2,
                2,
                True,
                4,
                1.2,
            ),
            Coat(
                lambda x, y: 0.6 * band(x, y),
                even(1.9),
                flow,
                0.055,
                0.04,
                0.4,
                0,
                2,
                False,
                8,
                0.6,
            ),
        ]

    def brow(grid: Grid) -> list[Coat]:
        """Hairs stand up at the nose, lie outwards in the middle and turn down at the tail."""

        def where(x: Array, y: Array) -> tuple[Array, Array]:
            u = (x - 6) / 48
            middle = 11.5 - 3.2 * np.sin(np.clip(u, 0, 1) * 2.2) + 3.5 * np.clip(u, 0, 1) ** 2
            half = 5.2 * np.clip(1 - 0.75 * np.clip(u, 0, 1) ** 1.8, 0, 1)
            return u, (y - middle) / half

        def body(x: Array, y: Array) -> Array:
            u, v = where(x, y)
            v = v + 0.22 * noise(x / 4, y / 4, 70, 3)
            ends = ramp(u, -0.05, 0.1) * (1 - ramp(u, 0.86, 1.06))
            return ends * np.exp(-(np.abs(v) ** 2.6) * 1.1)

        def flow(x: Array, y: Array) -> Array:
            u, v = where(x, y)
            up = -1.0 * (1 - ramp(u, -0.05, 0.4)) - 0.15
            return up + 0.55 * ramp(u, 0.45, 1.0) - 0.45 * np.clip(v, -1, 1) * ramp(u, 0.1, 0.4)

        def long(x: Array, y: Array) -> Array:
            u, _ = where(x, y)
            return 4.5 + 4.0 * ramp(u, 0, 0.4) - 3.0 * ramp(u, 0.7, 1.0)

        return [
            Coat(
                lambda x, y: 1.5 * body(x, y),
                long,
                flow,
                0.08,
                0.02,
                0.2,
                0.35,
                2.4,
                False,
                -2,
                1.5,
            ),
            Coat(
                lambda x, y: 0.8 * body(x, y), long, flow, 0.09, 0.03, 0.26, 0.4, 2.8, False, 4, 0.8
            ),
            Coat(
                lambda x, y: 0.08 * body(x, y) ** 0.5,
                long,
                flow,
                0.06,
                0.04,
                0.4,
                0,
                2,
                False,
                8,
                0.12,
            ),
        ]

    def body_hair(many: float, long: float, width: float, bend: float, way: float) -> list[Coat]:
        def flow(x: Array, y: Array) -> Array:
            return way + 0.45 * noise(x / 18, y / 18, 72, 2)

        def crowd(x: Array, y: Array) -> Array:
            return many * ramp(noise(x / 14, y / 14, 73, 3), -1.6, 0.8)

        return [
            Coat(crowd, even(0.6 * long), flow, 0.7 * width, bend, 0.3, 0.2, 5, False, 10, many),
            Coat(
                lambda x, y: 0.6 * crowd(x, y),
                even(long),
                flow,
                width,
                bend,
                0.35,
                0.4,
                5,
                False,
                2,
                many,
            ),
        ]

    dark: Lab = (21, 5, 8)
    face: Lab = (61, 13, 18)  # the brow of our own approved head
    return [
        tile(
            "shaven scalp, temple | concept",
            (100, 56, 5),
            61,
            lambda _: shaven(61, 42, 40, 1.8, 0.6),
            (left, (440, 180, 900, 430)),
            face,
            tone=(-9, -3, -4),
            under=0.95,
        ),
        tile(
            "shaven beard, upper lip | concept",
            (60, 44, 5),
            62,
            lambda _: shaven(62, 20, 22, 1.0, 1.5),
            (head, (505, 690, 755, 890)),
            face,
            under=0.95,
        ),
        tile(
            "short beard | concept",
            (34, 30, 10),
            63,
            beard,
            (man, (450, 150, 510, 210)),
            face,
            colour=dark,
            tone=(-17, -9, -8),
            under=0.8,
        ),
        tile(
            "brow | concept",
            (62, 24, 8),
            64,
            brow,
            (man, (508, 110, 560, 137)),
            face,
            colour=dark,
            tone=(-14, -8, -7),
            under=0.7,
        ),
        tile(
            "cropped scalp, hairline",
            (40, 28, 10),
            65,
            scalp,
            colour=dark,
            tone=(-15, -9, -8),
            under=0.85,
        ),
        tile(
            "forearm",
            (44, 30, 10),
            66,
            lambda _: body_hair(0.14, 11, 0.055, 0.03, 0.5),
            colour=(30, 8, 14),
            under=0.2,
        ),
        tile(
            "chest",
            (44, 30, 10),
            67,
            lambda _: body_hair(0.2, 12, 0.075, 0.055, 1.2),
            colour=dark,
            under=0.3,
        ),
    ]


PARTS = {"scars": scar_tiles, "small": small_tiles, "paint": paint_tiles, "hair": hair_tiles}


def sheet(tiles: Sequence[Tile], width: int = 2260) -> Image.Image:
    drawn = [draw(t) for t in tiles]
    places, x, y, tall = [], 0, 0, 0
    for d in drawn:
        if x and x + d.width > width:
            x, y, tall = 0, y + tall + 6, 0
        places.append((x, y))
        x, tall = x + d.width + 10, max(tall, d.height)
    out = Image.new("RGB", (max(width, *(d.width for d in drawn)), y + tall), (30, 30, 32))
    for d, place in zip(drawn, places, strict=True):
        out.paste(d, place)
    return out


def main() -> None:
    ask = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawTextHelpFormatter
    )
    ask.add_argument("--part", choices=PARTS)
    part = ask.parse_args().part
    if part:
        sheet(PARTS[part]()).save(HERE.parents[2] / "tmp" / "scratch" / f"marks_{part}.png")
        return
    whole = sheet([t for make in PARTS.values() for t in make()])
    for quality in range(88, 40, -4):
        whole.save(HERE / "marks.jpg", quality=quality, optimize=True)
        if (HERE / "marks.jpg").stat().st_size < 900_000:
            break


if __name__ == "__main__":
    main()
