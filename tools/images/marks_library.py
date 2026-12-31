"""Writes the marks that ship with the program: assets/marks (`src/python/PAINT.md`, section 9).

    python tools/images/marks_library.py            all of them, and library.json
    python tools/images/marks_library.py --only scar-old   some; the others stay as they are

The drawings are the functions of docs/analysis/human-paint/marks.py: code and a seed."""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from collections.abc import Callable
from pathlib import Path
from typing import Any

import cv2
import numpy as np
import numpy.typing as npt

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "assets" / "marks"
sys.path.insert(0, str(ROOT / "docs" / "analysis" / "human-paint"))

import marks as m  # type: ignore[import-not-found]  # noqa: E402

Array = npt.NDArray[np.float64]
Size = tuple[float, float, float]  # width and height in mm, texels a mm
FACE: m.Lab = (61.0, 13.0, 18.0)  # skin that hair stands on
DARK: m.Lab = (21.0, 5.0, 8.0)


def cut(size: Size, seed: int, **settings: Any) -> m.Mark:
    """A cut from side to side, a little bent."""
    rng = np.random.default_rng(seed)
    wide, high = size[0], size[1]
    way = [(wide * x, high / 2 + rng.uniform(-0.15, 0.15) * high) for x in (0.11, 0.4, 0.68, 0.89)]
    return m.scar(m.Grid(*size), way, seed, **settings)


def stitched(size: Size, seed: int, age: str) -> m.Mark:
    way = [(8.0, 22.0), (28.0, 14.0), (48.0, 17.0), (66.0, 11.0)]
    return m.stitched(m.Grid(*size), way, seed, age)


def on_skin(size: Size, seed: int, make: Callable[..., m.Mark], **settings: Any) -> m.Mark:
    """Paint that catches on pores: they are of a stand-in skin."""
    grid = m.Grid(*size)
    return make(grid, seed, m.plain_skin(grid, seed + 1000)[0], **settings)


def lips(size: Size, seed: int) -> m.Mark:
    grid = m.Grid(*size)
    _, _, border, creases = m.lips_ground(grid, seed)
    return m.lipstick(grid, seed, border, creases)


def stripe(grid: m.Grid, seed: int, skin: Array, tint: m.Lab) -> m.Mark:
    w, h = grid.width, grid.height
    way = [(0.06 * w, 0.54 * h), (0.36 * w, 0.46 * h), (0.68 * w, 0.52 * h), (0.94 * w, 0.46 * h)]
    return m.finger_stripe(grid, way, seed, skin, tint=tint)


def stubble(size: Size, seed: int) -> m.Mark:
    """Shaven hair in a patch that thins out on all sides."""
    grid = m.Grid(*size)
    w, h = grid.width, grid.height

    def crowd(x: Array, y: Array) -> Array:
        far = np.hypot((x / w - 0.5) / 0.46, (y / h - 0.5) / 0.46) + 0.09 * m.noise(
            x / 9, y / 9, seed, 3
        )
        thick = 0.9 + 0.08 * m.noise(x / 14, y / 14, seed + 2, 2)
        return np.asarray(1.2 * m.ramp((1 - far) / 0.55) * thick)

    def flow(x: Array, y: Array) -> Array:
        return np.asarray(1.5 + 0.4 * m.noise(x / 16, y / 16, seed + 3))

    coat = m.Coat(crowd, m.even(0.28), flow, 0.09, most=1.4, cut=True, strong=0.3, sunk=0.1)
    return m.hair(grid, seed, [coat], on=FACE, under=0.85)


def brow() -> m.Mark:
    return next(t.mark for t in m.hair_tiles() if t.name.startswith("brow"))


SCAR: Size = (74, 32, 5)
CLAW: Size = (74, 50, 5)
SPOT: Size = (20, 15, 8)
MARKS: dict[str, Callable[[], m.Mark]] = {
    "scar-fresh": lambda: cut(SCAR, 11, age="fresh", width=2.2, height=0.06, pull=0.02),
    "scar-healing": lambda: cut(SCAR, 12, age="healing", width=2.6, height=0.05),
    "scar-old": lambda: cut(SCAR, 13, age="old", width=3.4, height=-0.04, pull=0.045),
    "scar-raised": lambda: cut(SCAR, 14, age="healing", width=5.0, height=0.9, pull=0.05),
    "scar-sunken": lambda: cut(SCAR, 15, age="old", width=4.2, height=-0.6, pull=0.05),
    "scar-stitched-healing": lambda: stitched(SCAR, 16, "healing"),
    "scar-stitched-old": lambda: stitched(SCAR, 17, "old"),
    "claw-healing": lambda: m.claw(m.Grid(*CLAW), 18),
    "claw-old": lambda: m.claw(m.Grid(*CLAW), 19, "old", 0.4),
    "mole-flat": lambda: m.mole(m.Grid(*SPOT), 31),
    "mole-raised": lambda: m.mole(m.Grid(*SPOT), 37, 4.0, 0.9),
    "pimple": lambda: m.pimple(m.Grid(*SPOT), 33),
    "scratch": lambda: m.scratch(m.Grid(34, 15, 8), 34),
    "bruise": lambda: m.bruise(m.Grid(64, 48, 2.5), 35),
    "eye-shadow": lambda: on_skin((44, 20, 6), 41, m.eye_shadow),
    "eye-line": lambda: on_skin((44, 16, 8), 42, m.eye_line),
    "lip-colour": lambda: lips((60, 26, 8), 44),
    "blush": lambda: on_skin((84, 60, 2.5), 43, m.blush),
    "war-paint-red": lambda: on_skin((84, 34, 5), 45, stripe, tint=m.RED),
    "war-paint-white": lambda: on_skin((84, 34, 5), 49, stripe, tint=m.WHITE),
    "war-paint-black": lambda: on_skin((84, 34, 5), 50, stripe, tint=m.BLACK),
    "handprint": lambda: on_skin((176, 180, 3), 48, m.handprint),
    "stubble": lambda: stubble((60, 44, 5), 62),
    "brow": brow,
}


def codes(a: Array, middle: float, step: float) -> npt.NDArray[np.uint8]:
    return np.asarray(np.clip(np.round(middle + step * a), 0, 255), dtype=np.uint8)


def fade(mark: m.Mark) -> Array:
    """1 inside, 0 on the border of the picture: nothing ends in a ruled edge."""
    g = mark.grid
    rim = np.minimum(np.minimum(g.x, g.width - g.x), np.minimum(g.y, g.height - g.y))
    return np.asarray(m.ramp(rim, 0.0, 0.06 * min(g.width, g.height)))


def pictures(mark: m.Mark) -> dict[str, npt.NDArray[Any]]:
    """The PNG files of a mark, blue first; a file that would change nothing is left out."""
    inner = fade(mark)
    amount = codes(mark.amount * inner, 0, 255)
    colour = np.dstack([codes(mark.colour[..., c], 128, 2) for c in (2, 1, 0)] + [amount])
    colour[amount == 0, :3] = 128
    shine = codes(mark.shine * (amount > 0), 128, 255)
    keep = codes(1 - (1 - mark.keep) * inner, 0, 255)
    skin = np.dstack([codes(mark.cavity * inner, 0, 255), keep, shine])
    out: dict[str, npt.NDArray[Any]] = {"colour": colour, "skin": skin}
    micrometres = np.round(mark.relief * inner * 1000)
    if np.abs(micrometres).max() >= 1:
        out["relief"] = np.clip(32768 + micrometres, 0, 65535).astype(np.uint16)
    return out


def main() -> None:
    ask = argparse.ArgumentParser(description=__doc__)
    ask.add_argument("--only", nargs="+", choices=MARKS, metavar="name")
    only = ask.parse_args().only
    OUT.mkdir(exist_ok=True)
    index = OUT / "library.json"
    old = json.loads(index.read_text(encoding="utf-8"))["marks"] if index.exists() else {}
    listed: dict[str, Any] = {}
    for name, make in MARKS.items():
        if only and name not in only:
            listed[name] = old[name]
            continue
        mark = make()
        entry: dict[str, Any] = {"size_mm": mark.grid.width}
        for part, picture in pictures(mark).items():
            file = OUT / f"{name}_{part}.png"
            done, png = cv2.imencode(".png", picture, [cv2.IMWRITE_PNG_COMPRESSION, 9])
            if not done:
                raise RuntimeError(f"{file.name} cannot be written")
            file.write_bytes(png.tobytes())
            entry[part] = {
                "file": file.name,
                "sha256": hashlib.sha256(png.tobytes()).hexdigest(),
            }
        listed[name] = entry
    text = json.dumps({"schema": "uz/mark-library/1", "marks": listed}, indent=2)
    index.write_text(text + "\n", encoding="utf-8", newline="\n")
    sizes = {f.name: f.stat().st_size for f in OUT.glob("*.png")}
    for name in listed:
        print(name, sum(v for k, v in sizes.items() if k.startswith(name + "_")))
    print("all", sum(sizes.values()))


if __name__ == "__main__":
    main()
