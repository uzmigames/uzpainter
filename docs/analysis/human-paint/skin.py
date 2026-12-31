"""The skin of the head: the laid colour of our concept without light, lines and pores as relief.

    python docs/analysis/human-paint/skin.py paint    writes the maps into tmp/scratch/skin_new
    ... skin.py neck eyes        the body meets the neck, the iris gets darker
    ... skin.py render [all]     pictures of the new man (all: of today's too), with `look`
    ... skin.py measure show     concept against new in Lab, and face.jpg
    ... skin.py correct          the wide rest of it into skin_fix.npz, for the next paint

All lengths in mm, all colours in Lab. Everything but the laid colour comes from code and a seed."""

import json
import subprocess
import sys
from pathlib import Path
from typing import Any

import cv2
import numpy as np
from place import Array, Sheet, unit
from project import BASE, MIDDLE, OUT, VIEWS, basis, body, drawn, seen
from scipy.ndimage import map_coordinates
from scipy.spatial import cKDTree

NEW, OLD = OUT / "skin_new", OUT / "skin_old"
LOOK = "zig-out/release/bin/UzPainter.exe"
LIP_UP = np.array([47, 21, 14.5], np.float32)
RNG = np.random.default_rng(1231)
# how much of the fine picture of the concept the colour keeps (L; a and b), and the share of
# our own pores in relief and colour
MIX: dict[str, float] = {"L": 1.0, "ab": 1.0, "grain": 0.5, "dots": 0.0, "mottle": 0.0}
# crow's feet behind the outer corner of the eye: angle (down is -), start, length, depth in mm
CROW = ((-17, -3, 21, 0.30), (9, 7, 15, 0.12), (-7, 7, 20, 0.18), (-27, 5, 25, 0.26),
        (-43, 5, 27, 0.26), (-58, 8, 22, 0.18), (-36, 14, 16, 0.10))  # fmt: skip
# zone: middle of its bell (x, y, z), reach, space between pores, slope, roughness
ZONES: dict[str, tuple[tuple[float, float, float], float, float, float, float]] = {
    "forehead": ((0, 1735, 70), 34, 0.80, 0.12, 0.46),
    "nose": ((0, 1664, 88), 17, 0.62, 0.12, 0.42),
    "cheek": ((42, 1660, 50), 24, 0.85, 0.13, 0.50),
    "chin": ((0, 1600, 72), 20, 0.95, 0.13, 0.50),
    "lid": ((30, 1688, 50), 13, 0.60, 0.09, 0.50),
    "scalp": ((0, 1775, -30), 60, 0.80, 0.11, 0.51),
    "neck": ((0, 1585, 0), 55, 1.10, 0.15, 0.56),
}


def read(path: Path | str) -> Array:
    pic: Array = cv2.imread(path)
    if pic is None:
        raise FileNotFoundError(path)
    return pic


def soft(x: Array, a: float, b: float) -> Array:
    t = np.clip((x - a) / (b - a), 0, 1)
    return (t * t * (3 - 2 * t)).astype(np.float32)


def noise(at: Array, mm: float) -> Array:
    """Smooth noise in space, about -1 to 1, with waves of about `mm`."""
    grid = RNG.standard_normal((32, 32, 32)).astype(np.float32)
    return map_coordinates(grid, (at / mm).T, order=1, mode="grid-wrap") * 1.3


def zones(at: Array) -> Array:
    """The share of each zone at every point (n, zones), adding up to one."""
    q = np.abs(at * [1, 0, 0]) + at * [0, 1, 1]
    bell = [np.exp(-((q - z[0]) ** 2).sum(1) / (2 * z[1] ** 2)) + 1e-6 for z in ZONES.values()]
    all_ = np.stack(bell, 1).astype(np.float32)
    return all_ / all_.sum(1, keepdims=True)


def spread(at: Array, value: Array, ok: Array, mm: float) -> Array:
    """A value smoothed by a bell of `mm` in space, taken from the texels that are `ok`."""
    cell = np.floor(at / (mm / 2.5)).astype(np.int64) @ np.array([1, 4096, 4096**2])
    good = np.flatnonzero(ok)
    _, where, count = np.unique(cell[good], return_inverse=True, return_counts=True)
    many = np.maximum(count, 1)[:, None]
    group = [np.stack([np.bincount(where, a[good, j]) for j in range(a.shape[1])], 1) / many
             for a in (at, value)]  # fmt: skip
    few = np.flatnonzero(RNG.random(len(at)) < 0.02)
    d, i = cKDTree(group[0]).query(at[few], k=40, workers=8)
    w = np.exp(-((d / mm) ** 2) / 2 + (d[:, :1] / mm) ** 2 / 2)
    low = (group[1][i] * w[:, :, None]).sum(1) / w.sum(1)[:, None]
    d, i = cKDTree(at[few]).query(at, k=4, workers=8)
    w = 1 / (d + 0.05)
    return ((low[i] * w[:, :, None]).sum(1) / w.sum(1)[:, None]).astype(np.float32)


def pores(sheet: Sheet, gap: Array) -> Array:
    """Relief of round pores, 0 to -1, `gap` mm apart, with a weak weave between them."""
    area = np.linalg.norm(np.cross(sheet.step[:, :, 0], sheet.step[:, :, 1]), axis=1)
    many = area / gap**2 * 2.2
    pick = np.flatnonzero(RNG.random(len(area)) < many)
    p, r = sheet.at[pick].astype(float), gap[pick]
    luck = RNG.random(len(p))
    # twice: keep a point only when no luckier one is within its reach
    kept = np.zeros(len(p), bool)
    for _ in range(2):
        rest = np.flatnonzero(luck < 2)
        d, i = cKDTree(p[rest]).query(p[rest], k=9, workers=8)
        near = (d < 0.72 * r[rest, None]) & (i != np.arange(len(rest))[:, None])
        best = ~(near & (luck[rest][i] < luck[rest][:, None])).any(1)
        kept[rest[best]] = True
        luck[rest[best]] = -1
        gone = (near & (luck[rest][i] < 0)).any(1) & ~best
        luck[rest[gone]] = 3
    p, r = p[kept], r[kept]
    print("pores", len(p))
    deep = np.clip(RNG.gamma(2.2, 0.30, len(p)), 0.1, 1.5).astype(np.float32)
    wide = (0.19 * RNG.uniform(0.7, 1.35, len(p)) * r).astype(np.float32)
    warp = sheet.at + sheet.normal * 0  # bend the space a little, so that no cell is round
    warp = warp + np.stack([noise(sheet.at, 1.4) for _ in range(3)], 1) * 0.1 * gap[:, None]
    d, i = cKDTree(p).query(warp, k=2, workers=8)
    d = d.astype(np.float32)
    hole = np.exp(-((d[:, 0] / wide[i[:, 0]]) ** 2)) * deep[i[:, 0]]
    # the weave of the skin: short fine furrows that cross, in patches, not a net round every pore
    white = RNG.standard_normal((sheet.size, sheet.size)).astype(np.float32)
    weave = np.zeros(len(gap), np.float32)
    v, u = np.mgrid[-13:14, -13:14].astype(np.float32)
    for turn in (28, 62, 118, 152):
        c, s = np.cos(np.radians(turn)), np.sin(np.radians(turn))
        along, across = u * c + v * s, v * c - u * s
        bell = np.exp(-((along / 5.0) ** 2) - (across / 1.9) ** 2) * (1 - 0.9 * (across / 1.9) ** 2)
        got = cv2.filter2D(white, -1, bell - bell.mean())[sheet.on]
        weave += got / got.std() * np.clip(0.55 + 0.45 * noise(sheet.at, 6), 0, 1.2)
    return -0.55 * hole + 0.04 * weave


def crow(at: Array) -> Array:
    """The fan of creases beside the eye, mm: a narrow foot, wide shoulders."""
    out = np.zeros(len(at), np.float32)
    near_ = np.flatnonzero((np.abs(at - [0, 1683, 28]) < [90, 34, 40]).all(1) & (at[:, 2] > -5))
    p = at[near_]
    back = np.hypot(np.abs(p[:, 0]) - 44, p[:, 2] - 40) * np.sign(np.abs(p[:, 0]) - 44)
    up = p[:, 1] - 1689.5
    bent, weak = 0.9 * noise(p, 7) + 0.25 * noise(p, 2.5), 0.8 + 0.35 * noise(p, 6)
    for j, (turn, start, long, deep) in enumerate(CROW):
        a = np.radians(turn + np.where(p[:, 0] > 0, 1, -1) * (3 if j % 2 else -3))
        along = back * np.cos(a) + up * np.sin(a)
        off = up * np.cos(a) - back * np.sin(a) + bent - 0.012 * (along - start) ** 2
        t = (along - start) / long
        there = soft(t, 0, 0.3) * soft(-t, -1, -0.45) * weak * deep
        foot = 0.55 * np.exp(-((off / 0.4) ** 2)) + 0.75 * np.exp(-((off / 1.2) ** 2))
        out[near_] += there * (foot - 0.4 * np.exp(-((off / 3.0) ** 2)))
    return out


def slope(sheet: Sheet, high: Array) -> Array:
    """The gradient of a relief on the skin, as steps along the UV frame (right, up)."""
    pic = sheet.picture(high)
    x = cv2.Sobel(pic, cv2.CV_32F, 1, 0, scale=1 / 8)[sheet.on]
    y = cv2.Sobel(pic, cv2.CV_32F, 0, 1, scale=1 / 8)[sheet.on]
    a, b = sheet.step[:, :, 0], sheet.step[:, :, 1]
    aa, bb, ab = (a * a).sum(1), (b * b).sum(1), (a * b).sum(1)
    det = np.maximum(aa * bb - ab**2, 1e-9)
    g = a * ((bb * x - ab * y) / det)[:, None] + b * ((aa * y - ab * x) / det)[:, None]
    right = unit(a - sheet.normal * (a * sheet.normal).sum(1)[:, None])
    up = np.cross(sheet.normal, right)
    return np.stack([(g * right).sum(1), (g * up).sum(1)], 1)


def paint() -> None:
    p, n, uv, tri, mine = body()
    sheet = Sheet(p, n, uv, tri[mine], 4096)
    at, y = sheet.at, sheet.at[:, 1]
    side = np.abs(at[:, 0])
    z = np.load(OUT / "skin_lay.npz")
    lab, sky = z["lab"], np.clip(z["sky"] / 18, 0, 1)
    head = np.load(BASE.parent / "body/common-head.npz")
    mark = {k: np.r_[v, v * [-1, 1, 1]] * 1000 for k in head.files if k[:3] in ("lid", "lip")
            for v in [head[k]]}  # fmt: skip
    away = {k: cKDTree(v).query(at, workers=8)[0].astype(np.float32) for k, v in mark.items()}
    rim = np.minimum(away["lid_up"], away["lid_low"])
    seam = away["lip_line"]
    zone = zones(at)
    ear = soft(side, 72, 78) * soft(y, 1625, 1640) * soft(-y, -1712, -1702)
    lip = (y > 1612) & (side < 34) & (at[:, 2] > 44)

    # colour: what no view saw, and the eyeball at the rim of the lids, from the nearest sure skin
    sure = (z["sure"] > 0.02) & (rim > 1.6) & (lab[:, 0] > 12)
    good = np.flatnonzero(sure)[::23]
    bad = np.flatnonzero(~sure)
    d, i = cKDTree(at[good]).query(at[bad], k=16, workers=8)
    w = 1 / (d + 0.5) ** 2
    lab[bad] = (lab[good][i] * w[:, :, None]).sum(1) / w.sum(1)[:, None]

    # the light of lines and pores leaves the colour
    # (a broad dark place, under the lip or the nose, is no line: only what stands out of 3 mm)
    line = z["line"].astype(np.float32)
    line = np.clip(line - 0.02 - 0.8 * sheet.blur(line, 3), 0, 1)
    line = 0.3 * np.tanh(line / 0.2) * (1 - ear) * soft(-y, -1752, -1742) * soft(at[:, 2], -25, 5)
    line *= 1 - soft(-y, -1662, -1648) * soft(side, 36, 46)  # the outline of the jaw is no line
    line *= soft(rim, 1.0, 2.5) * (1 - lip * soft(-seam, -14, -9))
    line = line.astype(np.float32)
    free = np.exp(-line * 40) + 0.003
    wide = sheet.blur(lab * free[:, None], 5) / sheet.blur(free, 5)[:, None]
    # only a deep crease and the line of the mouth stay out: the grain itself is colour
    flat = (1 - soft(line, 0.05, 0.16)) * soft(np.where(lip, seam, 9), 0.8, 2.2)
    out = wide + (lab - wide) * flat[:, None] * [MIX["L"], MIX["ab"], MIX["ab"]]
    out = out.astype(np.float32)

    # the crown, where no view looks: only wide colour
    crown = soft(y, 1768, 1784)[:, None]
    out += (spread(at, wide, sure, 9) - out) * crown
    # shaven hair stands where the colour of the skin is grey: a soft tone, and single dots
    tint = spread(at, out, sure, 4)
    hair = soft(-np.hypot(tint[:, 1], tint[:, 2]), -18.6, -15.0) * soft(rim, 14, 20)
    hair *= (
        (1 - ear)
        * soft(np.linalg.norm(at - [0, 1664, 88], axis=1), 22, 32)
        * (1 - lip * soft(-seam, -9, -6))
    )
    area = np.linalg.norm(np.cross(sheet.step[:, :, 0], sheet.step[:, :, 1]), axis=1)
    dots = (RNG.random(len(at)) < area * 1.6 * hair) * RNG.uniform(0.4, 1, len(at))
    dots = sheet.blur(dots.astype(np.float32), 0.13)
    dots = np.minimum(dots / np.percentile(dots[dots > 0.01], 97), 1.3)
    out[:, 1:] *= 1.18  # the haze of the shine in the views had greyed them
    out[:, 0] -= MIX["dots"] * 5 * dots - 1.5 * hair
    # below the nostrils the shade of the nose left scraps: the skin over the lip goes on
    lip_skin = soft(sheet.normal[:, 2], 0.45, 0.75) * soft(-y, -1652, -1647) * soft(y, 1635, 1641)
    lip_skin *= soft(-side, -27, -20) * soft(at[:, 2], 50, 56)
    stripe = sure & (y > 1632) & (y < 1640) & (side < 26) & (at[:, 2] > 50)
    out += (spread(at, out, stripe, 5) - out) * lip_skin[:, None]
    # under the nose no view sees the skin well: one soft colour, no scraps of lines
    below = soft(-np.hypot(at[:, 0] / 1.5, at[:, 1] - 1648), -13, -8) * soft(at[:, 2], 55, 62)
    below *= soft(-sheet.normal[:, 1], 0.1, 0.5)
    calm = spread(at, out, sure & (sheet.normal[:, 1] > -0.75), 3.5)
    calm[:, 1:] += (np.array([14.5, 16.5], np.float32) - calm[:, 1:]) * 0.6
    out += (calm - out) * below[:, None]
    if (OUT / "skin_fix.npz").exists():
        out += np.load(OUT / "skin_fix.npz")["fix"]
    # the red of the lips between its two edges: the lay had the upper one in the shade
    top, low, crest = (np.interp(side, mark[k][:200, 0], mark[k][:200, 1])
                       for k in ("lip_top", "lip_low", "lip_line"))  # fmt: skip
    edge = 0.5 * noise(at, 3)
    mouth = lip * soft(top - at[:, 1] + edge, -1.3, 1.3) * soft(at[:, 1] - low + edge, -1.0, 1.4)
    mouth *= soft(-side, -31, -22)
    upper = soft(at[:, 1] - crest, -0.4, 0.8)[:, None]
    tone = np.array([51, 19.5, 12], np.float32) * (1 - upper) + LIP_UP * upper
    tone = tone + (out - sheet.blur(out, 3))
    out += (tone.astype(np.float32) - out) * 0.8 * mouth[:, None]

    # relief in mm
    gap = (zone @ [v[2] for v in ZONES.values()]).astype(np.float32)
    grain = pores(sheet, gap)
    # what the concept itself shows: folds of 1 to 6 mm, and its own grain among our pores
    real = (z["sure"] > 0.05) * (1 - ear) * soft(rim, 1, 3) * (1 - 0.8 * mouth)
    fine = z["fine"].astype(np.float32)
    wide_ = [sheet.blur(fine, mm) for mm in (0.15, 0.6, 0.9, 5.0)]
    fold = np.clip(wide_[1] - wide_[3], -0.35, 0.3) * real * (1 - 0.6 * hair)
    own = (wide_[0] - wide_[2]) * real
    own = own / np.maximum(np.sqrt(sheet.blur(own**2, 8)), 0.01)
    seen_ = np.sqrt(sheet.blur(grain**2, 8) - sheet.blur(grain, 8) ** 2)
    mottle = np.clip(own, -2.5, 2.5).astype(np.float32)
    grain = grain + 0.7 * mottle * seen_
    out[:, 0] += MIX["mottle"] * mottle  # the skin of the concept is mottled as fine as its pores
    # openings, wet rims, and low noise that parts the mirrored halves
    dark = soft(-sky, -0.14, -0.03)[:, None]
    out = out * (1 - dark) + (np.array([22, 14, 10], np.float32) + lip[:, None] * [10, 6, 3]) * dark
    wet = soft(-rim, -1.6, -0.5)
    out += wet[:, None] * np.array([-4, 7, 2], np.float32)
    out += np.stack([0.9 * noise(at, 28), 0.7 * noise(at, 22), 0.5 * noise(at, 25)], 1)

    want = zone @ np.array([v[3] for v in ZONES.values()], np.float32)
    steep = np.sqrt(sheet.blur((slope(sheet, grain) ** 2).sum(1), 6))
    grain = (
        MIX["grain"] * grain * want / np.maximum(steep, 1e-3) * (1 - 0.6 * ear) * soft(rim, 0.5, 3)
    )
    sculpt = (
        z["high"]
        * soft(-y, -1756, -1742)
        * soft(at[:, 2], -25, 5)
        * (0.35 + 0.65 * soft(rim, 8, 20))
    )
    # a crease has a narrow foot and wide shoulders
    line = 0.6 * sheet.blur(line, 0.35) + 0.9 * sheet.blur(line, 1.1) + 1.2 * sheet.blur(line, 2.6)
    twice = soft(sheet.blur(np.abs(sculpt), 1.2), 0.05, 0.14) * soft(-y, -1722, -1712)
    line *= 1 - 0.8 * twice  # the sculpt has this furrow already
    line *= 1 + 0.7 * soft(y, 1708, 1720)
    line = line + crow(at)
    small = 0.9 * fold + grain - 0.9 * line * (0.6 + 0.4 * soft(rim, 8, 20)) + 0.012 * dots
    high = sculpt + small
    print("mm: line", np.percentile(line, 99.5) * 0.9, "pores", np.percentile(-grain, 95))
    s = slope(sheet, high.astype(np.float32))
    s[:, 1] -= 0.45 * mouth * upper[:, 0]  # the upper lip of the mesh looks at the floor
    print("slope", {k: round(float(np.sqrt((s[zone.argmax(1) == j] ** 2).sum(1).mean())), 3)
                    for j, k in enumerate(ZONES)})  # fmt: skip
    way = unit(np.c_[-s, np.ones(len(s))])

    # small shadows go into the cavity, wide ones too: the viewer has no other
    # (soft and weak: a hard limit here draws plates with an edge)
    cut = -0.9 * line + 0.25 * grain + 0.3 * sculpt
    hollow = 1 - np.exp(-np.maximum(sheet.blur(cut, 1.5) - cut, 0) / 0.08)
    open_ = sky / (1 - 0.35 * (1 - sky))
    open_ += (1 - open_) * (0.35 * lip + 0.25 * mouth)
    cavity = open_ * (1 - 0.35 * hollow)
    rough = zone @ np.array([v[4] for v in ZONES.values()], np.float32)
    rough = rough - 0.12 * mouth - 0.16 * wet + 0.01 * noise(at, 12)
    save(sheet, "BaseColor", cv2.cvtColor(out[None].astype(np.float32), cv2.COLOR_LAB2RGB)[0])
    save(sheet, "ORM", np.stack([cavity, rough, 0 * rough], 1))
    save(sheet, "Normal", way * 0.5 + 0.5)
    np.savez(OUT / "skin_paint.npz", lab=out, high=high, grain=grain)


def eyes() -> None:
    """The small dark brown eyes of the concept: only the iris of today's changes."""
    v, u = np.mgrid[0:2048, 0:2048] - 1023.5
    far = np.hypot(u, v)
    iris = soft(far, 90, 130) * soft(-far, -470, -400)
    for of in "LR":
        name = f"preview_Eye_{of}_BaseColor.png"
        old = read(OUT / f"skin_eye_{of}.png") / 255
        lab = cv2.cvtColor(old.astype(np.float32), cv2.COLOR_BGR2LAB)
        dark = np.dstack([lab[:, :, 0] * 0.42 + 2, lab[:, :, 1] * 0.9, lab[:, :, 2] * 0.85])
        lab += (dark - lab) * iris[:, :, None]
        lab[:, :, 0] -= 9 * soft(far, 400, 470)  # the white is grey in the shade of the lids
        pic = cv2.cvtColor(lab, cv2.COLOR_LAB2BGR) * 255
        cv2.imwrite(str(NEW / name), pic.round().clip(0, 255).astype(np.uint8))


def neck() -> None:
    """The body takes the colour of the head: all of it at the seam, the mean of it further away."""
    p, n, uv, tri, mine = body()
    top = Sheet(p, n, uv, tri[mine], 4096)
    lab = np.load(OUT / "skin_paint.npz")["lab"]
    sheet = Sheet(p, n, uv, tri[~mine], 4096)
    old = read(OLD / "../skin_Body0_BaseColor.png")[:, :, ::-1]
    skin = cv2.cvtColor((old / 255).astype(np.float32), cv2.COLOR_RGB2LAB)[sheet.on]
    edge = np.unique(p[np.intersect1d(tri[mine], tri[~mine])].round(2), axis=0)
    if not len(edge):  # the two sheets do not share points
        both = cKDTree(p[np.unique(tri[mine])])
        q = p[np.unique(tri[~mine])]
        edge = np.unique(q[both.query(q)[0] < 0.01].round(2), axis=0)
    orm = [read(OUT / f"skin_{k}_ORM.png")[:, :, ::-1] / 255.0 for k in ("Head", "Body0")]
    lab = np.c_[lab, orm[0][top.on][:, :2]]
    skin = np.c_[skin, orm[1][sheet.on][:, :2]].astype(np.float32)
    mean = [value[cKDTree(s.at).query(edge, k=400, workers=8)[1]].mean(1)
            for s, value in ((top, lab), (sheet, skin))]  # fmt: skip
    change = mean[0] - mean[1]
    print("neck", len(edge), "points, head - body", change.mean(0).round(2), change.std(0).round(2))
    d, i = cKDTree(edge).query(sheet.at, k=12, workers=8)
    w = 1 / (d + 3) ** 2
    near = (change[i] * w[:, :, None]).sum(1) / w.sum(1)[:, None]
    share = np.exp(-((d[:, 0] / 45) ** 2))[:, None]
    skin += near * share + change.mean(0) * [1, 1, 1, 0, 0] * (1 - share)
    save(sheet, "BaseColor", cv2.cvtColor(skin[None, :, :3], cv2.COLOR_LAB2RGB)[0], "Body")
    save(sheet, "ORM", np.c_[skin[:, 3:], 0 * skin[:, 0]].clip(0, 1), "Body")
    (OUT / "skin_Body_Normal.png").write_bytes((OUT / "skin_Body0_Normal.png").read_bytes())
    shaded(NEW, str(OUT / "skin_Body_"), "Body")


def save(sheet: Sheet, name: str, value: Array, part: str = "Head") -> None:
    pic = sheet.picture(value.astype(np.float32))[:, :, ::-1]
    pic = pic * 255 + RNG.random((sheet.size, sheet.size, 1), np.float32) - 0.5
    file = OUT / f"skin_{part}_{name}.png"
    cv2.imwrite(
        str(file), pic.round().clip(0, 255).astype(np.uint8), [cv2.IMWRITE_PNG_COMPRESSION, 1]
    )


def lamp() -> None:
    """The soft neutral room of the concept: a bright top, a dim floor, a window before the face."""
    v, u = np.mgrid[0:256, 0:512]
    lift = 90 - (v + 0.5) / 256 * 180
    turn = ((u + 0.5) / 512 * 360 - 90 + 180) % 360 - 180  # 0 is the front
    sky = 0.9 + 0.35 * soft(lift, 10, 75) - 0.45 * soft(-lift, -5, 45)
    # dim round the camera, or the iris shows the room and turns grey
    sky = sky * (1 - 0.7 * np.exp(-((turn / 72) ** 4) - (lift / 30) ** 4))
    # the window that the eye shows, soft at its edge
    sky += 14 * soft(-np.abs(turn + 3), -9, -5) * soft(-np.abs(lift - 16), -7, -4)
    room = np.dstack([sky] * 3).astype(np.float32) * GAIN
    cv2.imwrite(str(OUT / "skin_room.hdr"), room)


GAIN = 1.35
SIDES = {
    "front": "Front-v2",
    "side": "Left-v2",
    "back": "Back-v1",
}  # seen from the concept's cameras
CLOSE = {
    "cheek": ("front", (690, 560), 330),
    "mouth": ("front", (627, 790), 330),
    "lines": ("front", (765, 400), 330),
}


def views() -> dict[str, Any]:
    cams = json.loads((OUT / "skin_cam.json").read_text())
    got: dict[str, Any] = {}
    for k, name in SIDES.items():
        az, el, _, x, y, size, _ = cams[name]
        way = basis(cams[name])
        mid = (MIDDLE + way[0] * (627 - x) / size + way[1] * (y - 627) / size) / 1000
        got[k] = [az, el, mid, 1.254 / size]
    for k, (of, (x, y), wide) in CLOSE.items():
        size = cams[SIDES[of]][5]
        mid = got[of][2] + np.array([x - 627, 627 - y, 0]) / size / 1000
        got[k] = [got[of][0], got[of][1], mid, wide / size / 1000]
    got["quarter"] = [32, 2, np.array([0, 1.661, 0.005]), 0.285]
    # `look` has z up, and its pictures are .72 as high as wide
    return {k: [a, e, [m[0], -m[2], m[1]], w / 0.72] for k, (a, e, m, w) in got.items()}


def shaded(folder: Path, kind: str, part: str) -> None:
    """The maps for `look`. It draws no occlusion: here, and only here, it goes into the colour."""
    pics = {k: read(f"{kind}{k}.png") for k in ("BaseColor", "ORM", "Normal")}
    pics["BaseColor"] = pics["BaseColor"] * (pics["ORM"][:, :, 2:] / 255.0) ** (1 / 2.2)
    for k, pic in pics.items():
        file = folder / f"preview_Skin_{part}_{k}.png"
        cv2.imwrite(str(file), np.round(pic).astype(np.uint8), [cv2.IMWRITE_PNG_COMPRESSION, 1])


def render() -> None:
    lamp()
    shaded(NEW, str(OUT / "skin_Head_"), "Head")
    (OUT / "skin_views.json").write_text(json.dumps(views()))
    for folder in (NEW, OLD) if "all" in sys.argv else (NEW,):
        cmd = [str(Path(LOOK).resolve()), "look", str(OUT / "skin_today.glb")]
        cmd += ["--maps", str(folder), "--out", str(folder / "out"), "--size", "1742"]
        cmd += ["--views", str(OUT / "skin_views.json"), "--light", str(OUT / "skin_room.hdr")]
        got = subprocess.run(cmd, capture_output=True, text=True)
        print(got.returncode, got.stdout[-300:], got.stderr[-300:])


PLACES = {  # patches of the front and side views, (x, y, half) in pixels of the concept
    "front": dict(forehead=(627, 330, 40), crown=(627, 90, 35), brow=(740, 425, 18),
                  bag=(765, 565, 14), nose=(627, 620, 16), cheek=(760, 640, 28),
                  jaw=(800, 800, 25), lip_up=(627, 780, 8), lip_low=(640, 803, 7),
                  chin=(627, 890, 30), beard=(720, 740, 14), neck=(627, 1080, 40)),
    "side": dict(temple=(560, 430, 30), scalp=(850, 180, 50), cheek_s=(450, 650, 35),
                 jaw_s=(520, 820, 35), ear=(840, 660, 14), neck_s=(800, 980, 50)),
}  # fmt: skip


def shot(folder: Path, name: str) -> Array:
    pic = read(folder / "out" / f"{name}.png")
    edge = (pic.shape[1] - pic.shape[0]) // 2
    return cv2.resize(
        pic[:, edge : edge + pic.shape[0]], (1254, 1254), interpolation=cv2.INTER_AREA
    )


def original(name: str) -> Array:
    of = CLOSE.get(name, (name, (627, 627), 1254))
    pic = read(str(VIEWS / f"Human-Male-Common-Head-{SIDES.get(of[0], 'ThreeQuarter-v1')}.png"))
    (x, y), h = of[1], of[2] // 2
    return pic[y - h : y + h, x - h : x + h]


def measure() -> None:
    for view, spots in PLACES.items():
        both = [cv2.cvtColor((a / 255).astype(np.float32), cv2.COLOR_BGR2LAB)
                for a in (original(view), shot(NEW, view))]  # fmt: skip
        for k, (x, y, h) in spots.items():
            a, b = (np.median(q[y - h : y + h, x - h : x + h], (0, 1)) for q in both)
            sharp = [q[:, :, 0] - cv2.GaussianBlur(q[:, :, 0], (0, 0), 3) for q in both]
            fine = [q[y - h : y + h, x - h : x + h].std().round(2) for q in sharp]
            print(f"{k:9}", b.round(1), "new-concept", (b - a).round(1), "grain", *fine)


def correct() -> None:
    """What still parts the picture from the concept goes into the colour, wide and weak."""
    p, n, uv, tri, mine = body()
    sheet = Sheet(p, n, uv, tri[mine], 4096)
    near_ = tri[(p[tri][:, :, 1] > 1400).all(1)]
    cams = json.loads((OUT / "skin_cam.json").read_text())
    total, much = np.zeros((len(sheet.at), 3), np.float32), np.full(len(sheet.at), 1e-4, np.float32)
    for view, name in SIDES.items():
        pair = [cv2.cvtColor((a / 255).astype(np.float32), cv2.COLOR_BGR2LAB)
                for a in (original(view), shot(NEW, view))]  # fmt: skip
        deep, way = drawn(cams[name], p, n, near_)
        facing = way @ basis(cams[name])[2]
        ok = (facing > 0.45) & (np.hypot(pair[0][:, :, 1], pair[0][:, :, 2]) > 7)
        ok &= (np.abs(pair[1] - pair[0])[:, :, 0] < 18) & (pair[0][:, :, 0] > 25)
        w = ok.astype(np.float32)
        gone = cv2.GaussianBlur((pair[0] - pair[1]) * w[:, :, None], (0, 0), 40)
        gone /= np.maximum(cv2.GaussianBlur(w, (0, 0), 40), 1e-3)[:, :, None]
        for flip in (1, -1) if view == "side" else (1,):
            turn = np.array([flip, 1, 1])
            q = seen(cams[name], sheet.at * turn)
            x, y = q[:, :2].astype(int).clip(0, 1253).T
            cos = (sheet.normal * turn) @ basis(cams[name])[2]
            share = np.clip(cos - 0.3, 0, 1) ** 2 * (q[:, 2] > deep[y, x] - 3) * ok[y, x]
            total += gone[y, x] * share[:, None]
            much += share
    fix = spread(sheet.at, total / much[:, None], much > 0.05, 9)
    fix = np.clip(fix * [0.6, 0.8, 0.8], [-5, -4, -5], [5, 4, 5])
    print("fix", np.percentile(fix, [5, 50, 95], axis=0).round(1).tolist())
    if (OUT / "skin_fix.npz").exists():
        fix = (fix + np.load(OUT / "skin_fix.npz")["fix"]).clip(-8, 8)
    np.savez(OUT / "skin_fix.npz", fix=fix.astype(np.float32))


def show(px: int = 600, name: str = "") -> None:
    """One sheet: a row a place, concept | new | round 1."""
    rows = []
    for k in ("front", "side", "quarter", "lines", "cheek", "mouth"):
        row = [cv2.resize(a, (px, px), interpolation=cv2.INTER_AREA)
               for a in (original(k), shot(NEW, k), shot(OLD, k))]  # fmt: skip
        for a, word in zip(row, ("concept", "new", "round 1"), strict=True):
            cv2.putText(a, f"{word}, {k}", (12, 28), 0, 0.7, (255, 255, 255), 2, cv2.LINE_AA)
        rows.append(np.hstack(row))
    file = OUT / name if name else Path(__file__).with_name("face.jpg")
    for quality in (90, 84, 76, 68, 60):
        cv2.imwrite(str(file), np.vstack(rows), [cv2.IMWRITE_JPEG_QUALITY, quality])
        if file.stat().st_size < 900_000:
            break


if __name__ == "__main__":
    for word in [a for a in sys.argv[1:] if a != "all"]:
        {
            "paint": paint,
            "neck": neck,
            "eyes": eyes,
            "render": render,
            "measure": measure,
            "show": show,
            "correct": correct,
        }[word]()
