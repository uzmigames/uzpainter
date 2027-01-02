"""Draws the cloths of the alpha library: woven, knitted, quilted, chain mail and leather.

Each is a folder `Cloth/<Name>` with `height.png` (16-bit grey) and `alpha.json`, the format of
section 10 of `src/python/PAINT.md`. They repeat on both sides. Everything is computed here from
the way the threads run or the grain lies; no picture of another is read.

    python -m tools.images.cloth_alphas <folder of the library> [name ...]
"""

from __future__ import annotations

import json
import sys
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path

import cv2
import numpy as np
import numpy.typing as npt

Floats = npt.NDArray[np.float64]
Draft = npt.NDArray[np.bool_]
SIDE = 1024


@dataclass(frozen=True)
class Cloth:
    """A drawn cloth: its heights in millimetres, and its size."""

    use: str
    width_mm: float
    length_mm: float
    mm: Floats


def threads(up: Draft, step_mm: float, seed: int, *, flat: float = 0.8) -> Floats:
    """A woven cloth. `up[row, column]`: the upright thread lies over the other one there.

    A thread is as wide as its step; it rises over the ones it crosses and dives under the others,
    and its twist shows as slanted lines.
    """
    rng = np.random.default_rng(seed)
    at: Floats = (np.arange(SIDE, dtype=np.float64) + 0.5) / SIDE
    heights = []
    for over in (up, ~up.T):
        # `over[place along, thread]`: `across` counts threads and `along` the ones they cross.
        crossings, count = len(over), len(over[0])
        across: Floats = at * float(count)
        along: Floats = at * float(crossings)
        thread = np.floor(across).astype(int)
        wide = 1 + 0.07 * rng.uniform(-1, 1, count)[thread]
        side = 2 * (across - thread - 0.5) / wide
        before = np.floor(along - 0.5).astype(int)
        part: Floats = np.asarray(along - 0.5 - before)[:, None]
        ease = part * part * (3 - 2 * part)
        sign = np.where(over, 1.0, -1.0)[:, thread]
        rise = sign[before % crossings] * (1 - ease) + sign[(before + 1) % crossings] * ease
        body = np.where(np.abs(side) < 1, np.clip(1 - side**2, 0, 1) ** (flat / 2), -0.3)
        phase = rng.uniform(0, 1, count)[thread]
        # Whole turns of the twist and whole swells fit the tile.
        twist = np.cos(2 * np.pi * (1.5 * along[:, None] + 0.75 * side + phase))
        waves = rng.integers(1, 4, count)[thread]
        swell = 1 + 0.06 * np.cos(2 * np.pi * (at[:, None] * waves + phase))
        heights.append(step_mm * (0.34 * rise + 0.5 * body * swell + 0.035 * twist * (body > 0)))
    woven: Floats = np.maximum(heights[0], heights[1].T)
    return woven


def tube(points: Floats, radius: float, side_mm: float, twist: float = 0.0) -> Floats:
    """The height from above of a tube round `points` (x, y, z in mm, in order), on a square tile
    that repeats. `twist` draws slanted lines on it, one every so many millimetres."""
    step = side_mm / SIDE
    out = np.full((SIDE, SIDE), -np.inf)
    reach = int(np.ceil(radius / step))
    dx, dy = np.meshgrid(*(np.arange(-reach, reach + 1) * step for _ in range(2)))
    way = np.cumsum(np.r_[0, np.linalg.norm(np.diff(points, axis=0), axis=1)])
    ahead = np.gradient(points[:, :2], axis=0)
    ahead /= np.maximum(np.linalg.norm(ahead, axis=1, keepdims=True), 1e-9)
    for (px, py, pz), gone, (ax, ay) in zip(points, way, ahead, strict=True):
        column, row = round(px / step), round(py / step)
        ox, oy = dx + column * step - px, dy + row * step - py
        inside = radius**2 - ox**2 - oy**2
        up = pz + np.sqrt(np.clip(inside, 0, None))
        if twist:
            side = (oy * ax - ox * ay) / radius
            turns = (gone + ox * ax + oy * ay) / twist
            up = up + 0.07 * radius * np.cos(2 * np.pi * turns + 3 * side)
        up[inside <= 0] = -np.inf
        rows = (np.arange(row - reach, row + reach + 1) % SIDE)[:, None]
        columns = np.arange(column - reach, column + reach + 1) % SIDE
        out[rows, columns] = np.maximum(out[rows, columns], up)
    return out


def floored(mm: Floats, below: float) -> Floats:
    """The ground `below` the lowest thread, where none lies."""
    out: Floats = np.maximum(mm, mm[np.isfinite(mm)].min() - below)
    return out


def knitted() -> Floats:
    """Plain knitting seen from its right side: each row of loops hangs in the one below."""
    loops, rows, side = 6, 8, 30.0
    w, h = side / loops, side / rows
    t = np.linspace(0, 2 * np.pi * loops, 260 * loops, endpoint=False)
    out = np.full((SIDE, SIDE), -np.inf)
    for row in range(rows):
        x = w * t / (2 * np.pi) + 0.27 * w * np.sin(2 * t)
        y = h * (row + 0.5) - 0.92 * h * np.cos(t)
        points = np.stack([x, y, -0.75 * np.cos(2 * t)], 1)
        out = np.maximum(out, tube(points, 1.05, side, twist=2.0))
    return floored(out, 0.5)


def mail() -> Floats:
    """Rings of wire, each through four others: the rows lean one way and the other."""
    rng = np.random.default_rng(7)
    columns, rows, side, ring = 5, 8, 40.0, 4.2
    w, h = side / columns, side / rows
    t = np.linspace(0, 2 * np.pi, 220, endpoint=False)
    out = np.full((SIDE, SIDE), -np.inf)
    for row in range(rows):
        lean = 0.2 if row % 2 else -0.2
        for column in range(columns):
            x0 = w * (column + 0.5 * (row % 2) + 0.25) + rng.uniform(-0.12, 0.12)
            y0 = h * (row + 0.5) + rng.uniform(-0.12, 0.12)
            across = ring * np.cos(t)
            points = np.stack([x0 + across, y0 + 0.9 * ring * np.sin(t), lean * across], 1)
            out = np.maximum(out, tube(points, 0.8, side))
    return floored(out, 0.6)


def quilted() -> Floats:
    """Padded diamonds between two crossing rows of stitches."""
    y, x = np.mgrid[0:SIDE, 0:SIDE] / SIDE
    # For each way the seams run: 0 on a seam, 1 in the middle between two.
    off = [1 - 2 * np.abs((way * 2) % 1 - 0.5) for way in (x + y, x - y)]
    out: Floats = 3.2 * np.sqrt(1 - (1 - np.minimum(*off)) ** 2.2)
    for line, other, along in ((*off, x - y), (*off[::-1], x + y)):
        stitch = np.clip(1 - (((along * 9) % 1 - 0.5) / 0.36) ** 2, 0, 1)
        across = np.clip(1 - (line / 0.035) ** 2, 0, 1)
        out += 0.9 * np.sqrt(stitch * across) * (other > 0.06)
    return out


def cells(
    count: int, seed: int, long: float = 1.0, bend: float = 0.0
) -> tuple[Floats, Floats, Floats]:
    """Cells round `count` by `count` strewn points: how far the edge is, in steps, and two chances.

    A cell is `long` times as wide as high, and its edges waver by `bend` steps. The chances are one
    number for the whole cell each.
    """
    rng = np.random.default_rng(seed)
    down = round(count * long)
    at = rng.uniform(0.12, 0.88, (down, count, 2))
    chance = rng.uniform(0, 1, (down, count, 2))
    y, x = (np.mgrid[0:SIDE, 0:SIDE] + 0.5) / SIDE
    x = x * count + bend * (waves(seed + 50, count) + 2 * waves(seed + 51, count // 3))
    y = y * down + bend * (waves(seed + 52, count) + 2 * waves(seed + 53, count // 3))
    near = np.full((SIDE, SIDE), np.inf)
    second = near.copy()
    mine = np.zeros((SIDE, SIDE, 2))
    for row in range(-2, 3):
        for column in range(-2, 3):
            r, c = np.floor(y).astype(int) + row, np.floor(x).astype(int) + column
            point = at[r % down, c % count]
            far = np.hypot(c + point[..., 0] - x, r + point[..., 1] - y)
            first = far < near
            second = np.where(first, near, np.minimum(second, far))
            near = np.where(first, far, near)
            mine = np.where(first[..., None], chance[r % down, c % count], mine)
    edge: Floats = second - near
    return edge, mine[..., 0], mine[..., 1]


def waves(seed: int, turns: int) -> Floats:
    """Soft unevenness from -1 to 1 that fits the tile, of at most `turns` waves across it."""
    rng = np.random.default_rng(seed)
    y, x = (np.mgrid[0:SIDE, 0:SIDE] + 0.5) / SIDE
    out = np.zeros((SIDE, SIDE))
    for _ in range(14):
        across, along = rng.integers(-turns, turns + 1, 2)
        out += np.cos(2 * np.pi * (across * x + along * y + rng.uniform()))
    soft: Floats = out / np.abs(out).max()
    return soft


def soft(mm: Floats, sigma: float) -> Floats:
    """Blurred by `sigma` texels, round the edges of the tile."""
    rim = int(4 * sigma) + 1
    out = cv2.GaussianBlur(np.pad(mm, rim, mode="wrap"), (0, 0), sigma)
    return np.asarray(out[rim:-rim, rim:-rim], dtype=np.float64)


def pebbled() -> Floats:
    """Leather with a round grain: soft pads of unlike height, and a few deeper folds."""
    edge, tall, _ = cells(26, 11, bend=0.3)
    fold, _, open_ = cells(5, 14, bend=0.5)
    pad = np.clip(edge / 0.8, 0, 1)
    out: Floats = (0.34 + 0.2 * tall) * np.sqrt(1 - (1 - pad) ** 2)
    out += 0.14 * open_ * np.clip(fold / 0.16, 0, 1) + 0.1 * waves(13, 4)
    fine: Floats = 0.012 * waves(15, 160)
    return soft(out, 3.2) + fine


def creased() -> Floats:
    """Smooth leather that was worn: a fine soft grain, pulled to one side, and creases along it."""
    grain, tall, _ = cells(40, 21, long=1.5, bend=0.3)
    large, _, open_ = cells(11, 22, long=1.8, bend=0.35)
    pad = np.clip(grain / 0.8, 0, 1)
    # A crease that stands out would show how the tile repeats.
    bent = np.clip(large / 0.2, 0, 1)
    out: Floats = (0.08 + 0.07 * tall) * np.sqrt(1 - (1 - pad) ** 2)
    out += (0.05 + 0.06 * open_) * bent * (2 - bent) + 0.04 * waves(23, 5)
    return soft(out, 2.2)


def places(count: int) -> tuple[npt.NDArray[np.int_], npt.NDArray[np.int_]]:
    row, column = np.mgrid[0:count, 0:count]
    return row, column


def plain(count: int, group: int = 1) -> Draft:
    """One over and one under, of `group` threads beside each other."""
    row, column = places(count)
    return np.asarray((row // group + column // group) % 2 == 0)


def twill(count: int) -> Draft:
    """Two over and two under, one thread further in every row."""
    row, column = places(count)
    return np.asarray((column + row) % 4 < 2)


def herringbone(count: int, band: int) -> Draft:
    """A twill that turns back after every `band` threads, half a step off where it turns."""
    row, column = places(count)
    back = (column // band) % 2 == 1
    slant = np.where(back, 1 - column % band, column % band)
    return np.asarray((slant + row) % 4 < 2)


def satin(count: int) -> Draft:
    """The upright threads show; each dives once in five."""
    row, column = places(count)
    return np.asarray((column * 2 + row) % 5 != 0)


CLOTHS: dict[str, Callable[[], Cloth]] = {
    "Plain_Weave": lambda: Cloth(
        "Sackcloth, canvas and coarse linen: one over, one under, threads of 1.5 mm.",
        24,
        24,
        threads(plain(16), 1.5, 1),
    ),
    "Twill": lambda: Cloth(
        "Trousers, capes and work clothes: slanted ridges, threads of 1.5 mm.",
        24,
        24,
        threads(twill(16), 1.5, 2),
    ),
    "Herringbone": lambda: Cloth(
        "Wool of cloaks and coats: the slant turns back every 12 mm, threads of 1.5 mm.",
        48,
        48,
        threads(herringbone(32, 8), 1.5, 3),
    ),
    "Basket_Weave": lambda: Cloth(
        "Coarse bags, belts of cord and armour of straw: two threads beside each other.",
        32,
        32,
        threads(plain(16, 2), 2.0, 4),
    ),
    "Satin": lambda: Cloth(
        "Robes and linings: smooth, the upright threads show. Lay it at half its depth.",
        20,
        20,
        threads(satin(20), 1.0, 5, flat=0.6),
    ),
    "Knitted_Wool": lambda: Cloth(
        "Pullovers, caps and socks: loops of 5 mm, their points down.", 30, 30, knitted()
    ),
    "Chain_Mail": lambda: Cloth(
        "Shirts and hoods of mail: rings of 8 mm, each through four others. Metal where high.",
        40,
        40,
        mail(),
    ),
    "Quilted_Diamonds": lambda: Cloth(
        "Padded jackets under armour: diamonds of 40 mm between two rows of stitches.",
        80,
        80,
        quilted(),
    ),
    "Leather_Pebbled": lambda: Cloth(
        "Boots, belts, saddles and bags of thick hide: round pads of 2 mm between furrows.",
        52,
        52,
        pebbled(),
    ),
    "Leather_Creased": lambda: Cloth(
        "Gloves, jackets and straps of thin worn leather: a fine grain, creases across the tile.",
        48,
        48,
        creased(),
    ),
}


def write(library: Path, name: str) -> None:
    cloth = CLOTHS[name]()
    low, high = float(cloth.mm.min()), float(cloth.mm.max())
    folder = library / "Cloth" / name
    folder.mkdir(parents=True, exist_ok=True)
    grey = np.rint((cloth.mm - low) / (high - low) * 65535).astype(np.uint16)
    written, png = cv2.imencode(".png", grey, [cv2.IMWRITE_PNG_COMPRESSION, 9])
    assert written
    (folder / "height.png").write_bytes(png.tobytes())
    # Half of it goes in and half stands out, so that a cloth is as thick as the body under it says.
    half = round((high - low) / 2, 4)
    about = {
        "name": name,
        "title": name.replace("_", " "),
        "kind": "Cloth",
        "use": cloth.use,
        "width_mm": cloth.width_mm,
        "length_mm": cloth.length_mm,
        "low_mm": -half,
        "high_mm": half,
        "tiles": "both",
        "source": {"made_by": "UzPainter, tools/images/cloth_alphas.py"},
    }
    (folder / "alpha.json").write_bytes((json.dumps(about, indent=2) + "\n").encode())


def main(arguments: list[str]) -> int:
    if not arguments:
        print(__doc__)
        return 2
    for name in arguments[1:] or CLOTHS:
        write(Path(arguments[0]), name)
        print(name)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
