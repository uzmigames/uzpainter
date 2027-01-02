"""A map of half the side enlarged twice, against the same map made at its full side.

    python docs/analysis/upscaled-textures/compare.py

`cubic` and `lanczos` are OpenCV's. `fsr1` follows FsrEasuF and FsrRcasF of AMD's `ffx_fsr1.h`
(FidelityFX FSR 1, MIT licence), read for this test; nothing of it is in the program. Prints a table
and writes the sheets beside this file. The models are only read."""

from pathlib import Path

import cv2
import numpy as np
import numpy.typing as npt

Image = npt.NDArray[np.float32]
HERE = Path(__file__).parent
ASSETS = Path("G:/UzmiGames/Assets3D")
BACK = ASSETS / "Creatures/Demons/Abyssal Broodback/Final/T_AbyssalBroodback_Body"


def read(path: Path) -> Image:
    """0 to 1, blue first, always three channels."""
    im = cv2.imread(str(path), cv2.IMREAD_UNCHANGED)
    if im is None:
        raise FileNotFoundError(path)
    im = im.astype(np.float32) / np.iinfo(im.dtype).max
    return np.repeat(im[..., None], 3, 2) if im.ndim == 2 else im[..., :3]


def easu(im: Image) -> Image:
    """FsrEasuF for twice the side: every pixel of the output from twelve around it."""
    high, wide = im.shape[:2]
    p = (np.stack(np.meshgrid(np.arange(2 * wide), np.arange(2 * high)), -1) + 0.5) / 2 - 0.5
    f = np.floor(p).astype(int)
    px, py = np.moveaxis((p - f).astype(np.float32), -1, 0)

    def at(dx: int, dy: int) -> Image:
        rows = np.clip(f[..., 1] + dy, 0, high - 1)
        return im[rows, np.clip(f[..., 0] + dx, 0, wide - 1)]

    places = [(0, -1), (1, -1), (-1, 1), (0, 1), (0, 0), (-1, 0)]
    places += [(1, 1), (2, 1), (2, 0), (1, 0), (1, 2), (0, 2)]
    tap = {k: at(*k) for k in places}
    light = {k: v[..., 0] * 0.5 + v[..., 2] * 0.5 + v[..., 1] for k, v in tap.items()}
    dx, dy, edge = (np.zeros(px.shape, np.float32) for _ in range(3))
    for (x, y), w in {
        (0, 0): (1 - px) * (1 - py),
        (1, 0): px * (1 - py),
        (0, 1): (1 - px) * py,
        (1, 1): px * py,
    }.items():
        c = light[x, y]
        for total, before, after in (
            (dx, light[x - 1, y], light[x + 1, y]),
            (dy, light[x, y - 1], light[x, y + 1]),
        ):
            slope = after - before
            total += slope * w
            most = np.maximum(np.maximum(abs(after - c), abs(c - before)), 1e-6)
            edge += np.minimum(abs(slope) / most, 1) ** 2 * w
    size = np.hypot(dx, dy)
    flat = size**2 < 1 / 32768
    dx, dy = (
        np.where(flat, 1, dx / np.maximum(size, 1e-9)),
        np.where(flat, 0, dy / np.maximum(size, 1e-9)),
    )
    edge = (edge / 2) ** 2
    stretch = 1 / np.maximum(abs(dx), abs(dy))
    long, short = 1 + (stretch - 1) * edge, 1 - 0.5 * edge
    lobe = 0.5 + (0.25 - 0.04 - 0.5) * edge
    total, weight = np.zeros((*px.shape, 3), np.float32), np.zeros(px.shape, np.float32)
    for (x, y), colour in tap.items():
        ox, oy = x - px, y - py
        d = np.minimum(
            ((ox * dx + oy * dy) * long) ** 2 + ((oy * dx - ox * dy) * short) ** 2, 1 / lobe
        )
        w = (25 / 16 * (0.4 * d - 1) ** 2 - 9 / 16) * (lobe * d - 1) ** 2
        total += colour * w[..., None]
        weight += w
    near = np.stack([tap[k] for k in ((0, 0), (1, 0), (0, 1), (1, 1))])
    return np.clip(total / weight[..., None], near.min(0), near.max(0)).astype(np.float32)


def rcas(im: Image, stops: float = 0.2) -> Image:
    """FsrRcasF: sharper, as far as the four beside it allow."""
    q = np.pad(im, ((1, 1), (1, 1), (0, 0)), "edge")
    four = np.stack([q[:-2, 1:-1], q[1:-1, :-2], q[1:-1, 2:], q[2:, 1:-1]])
    low, high = four.min(0), four.max(0)
    lobe = np.maximum(
        -low / np.maximum(4 * high, 1e-6), (1 - high) / np.minimum(4 * low - 4, -1e-6)
    )
    lobe = np.clip(lobe.max(-1, keepdims=True), -(0.25 - 1 / 16), 0) * 2**-stops
    return ((lobe * four.sum(0) + im) / (4 * lobe + 1)).astype(np.float32)


def halved(im: Image, kind: str) -> Image:
    """What a map of half the side would hold, if nothing else differed."""
    if kind == "BaseColor":
        return cv2.resize(im**2.2, None, fx=0.5, fy=0.5, interpolation=cv2.INTER_AREA) ** (1 / 2.2)
    return cv2.resize(im, None, fx=0.5, fy=0.5, interpolation=cv2.INTER_AREA)


def unit(im: Image) -> Image:
    n = im * 2 - 1
    return n / np.maximum(np.linalg.norm(n, axis=-1, keepdims=True), 1e-6)


def error(kind: str, got: Image, real: Image) -> float:
    """Degrees for a normal map, else the root of the mean square in steps of 8 bits."""
    if kind == "Normal":
        turn = np.clip((unit(got) * unit(real)).sum(-1), -1, 1)
        return float(np.degrees(np.arccos(turn)).mean())
    return float(255 * np.sqrt(((got - real) ** 2).mean()))


def shown(kind: str, im: Image, box: int) -> Image:
    part = im[:box, :box]
    return cv2.resize(part, None, fx=3, fy=3, interpolation=cv2.INTER_NEAREST)


def compare(name: str, maps: dict[str, tuple[Image, Image]], box: int = 160) -> None:
    rows = []
    for kind, (small, real) in maps.items():
        made = {
            "2K": cv2.resize(small, None, fx=2, fy=2, interpolation=cv2.INTER_LINEAR),
            "cubic": cv2.resize(small, None, fx=2, fy=2, interpolation=cv2.INTER_CUBIC),
            "lanczos": cv2.resize(small, None, fx=2, fy=2, interpolation=cv2.INTER_LANCZOS4),
            "fsr1": rcas(easu(small)),
        }
        made = {k: np.clip(v, 0, 1) for k, v in made.items()}
        if kind == "Normal":
            made = {k: unit(v) / 2 + 0.5 for k, v in made.items()}
        blank = error(kind, np.broadcast_to(real.mean((0, 1)), real.shape), real)
        told = "  ".join(f"{k} {error(kind, v, real):6.2f}" for k, v in made.items())
        print(f"{name:10} {kind:10} {told}   (one flat tone {blank:6.2f})")
        rows.append(np.hstack([shown(kind, v, box) for v in (made["2K"], made["fsr1"], real)]))
    sheet = np.rint(255 * np.clip(np.vstack(rows), 0, 1)).astype(np.uint8)
    for column, word in enumerate(("2K", "2K -> 4K, FSR 1", "4K")):
        for colour, off in ((0, 1), (255, 0)):
            spot = (3 * box * column + 10 + off, 26 + off)
            cv2.putText(
                sheet, word, spot, cv2.FONT_HERSHEY_SIMPLEX, 0.7, (colour,) * 3, 2, cv2.LINE_AA
            )
    cv2.imwrite(str(HERE / f"{name}.jpg"), sheet, [cv2.IMWRITE_JPEG_QUALITY, 92])


def busiest(im: Image, box: int) -> tuple[slice, slice]:
    """The part of the map with the most in it."""
    light = im.mean(-1)
    change = abs(np.diff(light, axis=0))[:, :-1] + abs(np.diff(light, axis=1))[:-1]
    sums = cv2.blur(change, (box, box))[box // 2 : -box // 2, box // 2 : -box // 2]
    row, column = np.unravel_index(np.argmax(sums), sums.shape)
    return slice(row // 2 * 2, row // 2 * 2 + box), slice(column // 2 * 2, column // 2 * 2 + box)


def main() -> None:
    kinds = ("BaseColor", "Normal", "ORM")
    full = {k: read(Path(f"{BACK}_{k}.png")) for k in kinds}
    spot = busiest(full["BaseColor"], 1024)
    creature = {k: v[spot] for k, v in full.items()}
    compare("creature", {k: (halved(v, k), v) for k, v in creature.items()})
    scratch = HERE.parents[2] / "tmp/scratch"  # the trousers in chain mail, painted at both sizes
    if (scratch / "up-4096-Trousers_Normal.png").exists():
        large = {k: read(scratch / f"up-4096-Trousers_{k}.png") for k in kinds}
        small = {k: read(scratch / f"up-2048-Trousers_{k}.png") for k in kinds}
        rows, columns = busiest(large["BaseColor"], 1024)
        half = slice(rows.start // 2, rows.stop // 2), slice(columns.start // 2, columns.stop // 2)
        compare("mail", {k: (small[k][half], large[k][rows, columns]) for k in kinds})


if __name__ == "__main__":
    main()
