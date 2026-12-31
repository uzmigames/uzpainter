# ruff: noqa: E501
"""One set of eye maps, square, seen from the front, pupil in the middle: colour, normal, and occlusion/roughness/height (an eye has no metal).
Everything is computed from a seed, nothing is drawn by hand:
  iris   some thousand strands, laid from the back to the front. They run from the pupil to the rim, bend with a slow noise, and part round hollows
         (crypts), so that they gather into bundles between them. Each strand has a width, a height and a colour; the relief comes from the same strands.
  white  trees of vessels that are grown: they enter under the lids and at the corners, wind, fork and thin on their way to the iris.
No light is painted in. The other eye uses the same set turned by half a turn, so left and right are never mirror images.
Lengths in units of the iris: 1 = its edge. On the white they are measured along the ball; `warp` says where a length lies in the picture."""

import cv2
import numpy as np
from numba import njit
from scipy.ndimage import gaussian_filter, gaussian_filter1d
from scipy.spatial import cKDTree

LIMIT = 1.12  # up to here the picture is true to size; the white beyond it is drawn together
TIGHT = 1.3  # how much more the far white is drawn together than the near one


def smooth(x, a, b):
    return (lambda t: t * t * (3 - 2 * t))(np.clip((x - a) / (b - a), 0, 1))


def mix(a, b, k):
    return a + (b - a) * (k if np.ndim(k) < 2 else k[..., None])


PUPIL = {
    "round": (0.30, 0.30, 2.0),
    "level": (0.50, 0.235, 2.7),
    "slit": (0.125, 0.76, 1.6),
}  # half width, half height, roundness (2 = ellipse, more = bar, less = pointed)

PLAIN = dict(
    seed=1,
    share=0.66,  # part of the picture's width that the iris takes
    iris=0.5,  # half width of the iris in radii of the ball
    reach=95,  # degrees from the middle to the edge of the picture
    # ---- pupil
    pupil="round",
    open=1.0,
    ragged=0.012,  # how uneven its edge is
    ruff=0.030,  # width of the dark beads at its edge
    granules=0,  # lumps that hang into it above and below (llama, goat, horse)
    # ---- iris
    deep=(60, 34, 18),  # the back
    mid=(140, 90, 45),
    light=(214, 170, 104),  # the palest strands
    inner=(150, 84, 34),  # the second colour, round the pupil
    inner_width=0.22,
    rim=(30, 18, 14),
    hole=(5, 4, 4),
    strands=1.0,  # how many
    thick=1.0,  # how wide
    wander=1.0,  # how much they bend
    contrast=1.0,  # how much their colours differ
    crypts=14,
    slits=40,  # small hollows
    collar=0.30,  # where the ring round the pupil lies, 0 pupil, 1 rim
    wreath=1.0,  # how strong that ring is
    furrows=0.5,
    flecks=7,  # spots of pigment
    net=0.0,  # dark net over the strands (reptile)
    mottle=0.35,
    rim_width=0.16,
    # ---- white
    white=(206, 192, 172),
    corner=(176, 118, 100),
    fresh=(178, 34, 28),
    old=(104, 24, 44),
    faded=(196, 112, 92),  # three colours of vessels
    blood=0.35,
    veins=26,  # trees
    vein_width=1.0,
    capillaries=500,
    age=0.35,
)


class Field:
    """Noise of about -1 to 1 that is periodic in the turn."""

    def __init__(self, seed):
        self.rng = np.random.default_rng(seed)

    def __call__(self, turn, depth, around, along):
        rows = int(np.ceil(along * 1.6)) + 8
        g = self.rng.normal(size=(rows, int(around))).astype(np.float32)
        g = np.pad(g, ((0, 0), (4, 4)), mode="wrap")
        x = np.mod(turn / (2 * np.pi), 1) * int(around) + 4
        y = np.clip((depth + 0.3) * along + 3, 0, rows - 1) + np.zeros_like(x)
        x, y = x.astype(np.float32), y.astype(np.float32)
        return cv2.remap(g, x, y, cv2.INTER_CUBIC, borderMode=cv2.BORDER_REPLICATE) * 0.72


def soft(rng, n, sigma):
    """Even noise, blobs of `sigma` of the picture's width."""
    small = max(16, min(n, int(6 / sigma)))
    q = gaussian_filter(rng.normal(size=(small, small)), sigma * small, mode="wrap")
    return cv2.resize((q / q.std() / 2).astype(np.float32), (n, n), interpolation=cv2.INTER_CUBIC)


# ---------------------------------------------------------------- where things lie
def warp(S, arc, back=False):
    """Length along the ball from the middle -> distance from the middle of the picture, both in units of the iris; and back."""
    room = 0.985 / S["share"] - LIMIT
    span = (np.radians(S["reach"]) - np.arcsin(min(LIMIT * S["iris"], 0.98))) / S["iris"]
    all_ = 1 - np.exp(-TIGHT)
    if back:
        x = np.clip((arc - LIMIT) / room, 0, 1)
        return np.where(arc <= LIMIT, arc, LIMIT - span / TIGHT * np.log(1 - x * all_))
    x = np.clip((arc - LIMIT) / span, 0, 1.0)
    return np.where(arc <= LIMIT, arc, LIMIT + room * (1 - np.exp(-TIGHT * x)) / all_)


def outline(S, t):
    """Half width, half height and roundness of the line of equal depth t (0 the pupil's edge, 1 the rim, below 0 in the hole)."""
    a, b, p = PUPIL[S["pupil"]]
    a, b = a * S["open"], b * (S["open"] if S["pupil"] == "round" else 1)
    k, near = np.maximum(t, 0), np.maximum(1 + np.minimum(t, 0) * 1.2, 0.02)
    return (a + (1 - a) * k) * near, (b + (1 - b) * k) * near, p + (2 - p) * np.minimum(k * 1.4, 1)


def place(S, turn, t):
    A, B, q = outline(S, t)
    c, s = np.cos(turn), np.sin(turn)
    return A * np.sign(c) * np.abs(c) ** (2 / q), B * np.sign(s) * np.abs(s) ** (2 / q)


def space(S, X, Y):
    """The other way round: turn and depth of every place."""
    ax, ay = (np.abs(v).astype(np.float32) + 1e-6 for v in (X, Y))
    lo, hi = np.full(X.shape, -0.8, np.float32), np.full(X.shape, 2.4, np.float32)
    for _ in range(15):
        t = (lo + hi) / 2
        A, B, q = outline(S, t)
        out = (ax / A) ** q + (ay / B) ** q > 1
        lo, hi = np.where(out, t, lo), np.where(out, hi, t)
    A, B, q = outline(S, t)
    return np.arctan2(np.sign(Y) * (ay / B) ** (q / 2), np.sign(X) * (ax / A) ** (q / 2)), t


# ---------------------------------------------------------------- laying strands and vessels
@njit(cache=False)
def _lay(PX, PY, box, seg, tint, colour, high, cover, dent):
    """Round threads, one after another over what is there. seg: x0 y0 x1 y1, half widths, strengths, heights. dent: how dark a thread is at its sides."""
    for i in range(len(seg)):
        x0, y0, x1, y1, w0, w1, a0, a1, h0, h1 = seg[i]
        dx, dy = x1 - x0, y1 - y0
        long = dx * dx + dy * dy
        if long < 1e-14:
            continue
        for r in range(box[i, 0], box[i, 1]):
            for c in range(box[i, 2], box[i, 3]):
                ex, ey = PX[r, c] - x0, PY[r, c] - y0
                u = (ex * dx + ey * dy) / long
                if u < 0 or u >= 1:
                    continue
                gx, gy = ex - u * dx, ey - u * dy
                w = w0 + (w1 - w0) * u
                q = (gx * gx + gy * gy) / (w * w)
                if q >= 1:
                    continue
                up = np.sqrt(1 - q)
                k = (a0 + (a1 - a0) * u) * min(1.0, up * 1.5)
                lit = 1 - dent * (1 - up)
                for m in range(3):
                    z = (tint[i, m] + (tint[i, m + 3] - tint[i, m]) * u) * lit
                    colour[r, c, m] += (z - colour[r, c, m]) * k
                z = h0 + (h1 - h0) * u + w * up
                if z > high[r, c]:
                    high[r, c] += (z - high[r, c]) * min(1.0, k * 1.3)
                cover[r, c] += (1 - cover[r, c]) * k


def lay(S, sheet, x, y, wide, strong, height, tint, dent=0.45, flat=True):
    """x, y, wide, strong, height: threads x points (NaN ends a thread early); tint: threads x points x 3."""
    PX, PY, colour, high, cover = sheet
    n = len(PX)
    s = [np.stack([v[:, :-1], v[:, 1:]], -1).reshape(-1, 2) for v in (x, y, wide, strong, height)]
    seg = np.stack([s[0][:, 0], s[1][:, 0], s[0][:, 1], s[1][:, 1]], 1)
    seg = np.concatenate([seg, s[2], s[3], s[4]], 1)
    tone = np.concatenate([tint[:, :-1], tint[:, 1:]], -1).reshape(-1, 6)
    ok = np.isfinite(seg).all(1) & (s[3].max(1) > 0.004) & (s[2].max(1) > 0)
    seg, tone = seg[ok], tone[ok]
    k = np.ones((len(seg), 2))
    if not flat:
        r = np.hypot(seg[:, [0, 2]], seg[:, [1, 3]])
        k = warp(S, r) / np.maximum(r, 1e-9)
    f = S["share"] * n / 2
    px = n / 2 + np.stack([seg[:, 0] * k[:, 0], seg[:, 2] * k[:, 1]], 1) * f
    py = n / 2 - np.stack([seg[:, 1] * k[:, 0], seg[:, 3] * k[:, 1]], 1) * f
    edge = seg[:, 4:6].max(1) * f * 1.03 + 1.5
    box = np.stack(
        [py.min(1) - edge, py.max(1) + edge + 1, px.min(1) - edge, px.max(1) + edge + 1], 1
    )
    box = np.clip(box, 0, n).astype(np.int64)
    _lay(PX, PY, box, seg, tone, colour, high, cover, dent)


# ---------------------------------------------------------------- iris
def iris(S, C, X, Y, turn, t):
    n = len(X)
    f, rng = Field(S["seed"]), np.random.default_rng(S["seed"] + 100)
    full = np.linspace(0, 2 * np.pi, 4001)
    ring = (
        1
        + 0.20 * f(full, 0 * full, 7, 1)
        + 0.16 * f(full, 0 * full, 23, 1)
        + 0.10 * f(full, 0 * full, 61, 1)
    )
    ring = S["collar"] * ring.reshape(-1)

    def ring_at(a):
        return np.interp(np.mod(a, 2 * np.pi), full, ring)

    # places that are evenly spread along the line half way, whatever the shape of the pupil
    e = np.stack(place(S, full, 0.45), 1)
    way = np.r_[0, np.cumsum(np.hypot(*np.diff(e, axis=0).T))]

    def spread(k):
        return np.interp((np.arange(k) + rng.uniform(-0.5, 0.5, k)) / k % 1 * way[-1], way, full)

    # ---- hollows: turn, depth, half length, half width
    big, little = int(S["crypts"]), int(S["slits"])
    hollows = np.concatenate(
        [
            np.stack(
                [
                    spread(big),
                    S["collar"] + rng.uniform(0.08, 0.40, big),
                    rng.uniform(0.10, 0.22, big),
                    rng.uniform(0.035, 0.095, big),
                ],
                1,
            ),
            np.stack(
                [
                    spread(little),
                    S["collar"] + rng.uniform(-0.05, 0.60, little),
                    rng.uniform(0.05, 0.13, little),
                    rng.uniform(0.008, 0.026, little),
                ],
                1,
            ),
        ]
    )

    def part(a, d, much):
        """Strands go round the hollows and gather at their sides."""
        for at, depth, long, wide in hollows:
            room = np.clip(1 - ((d - depth) / long) ** 2, 0, 1) ** 1.2 * wide * much
            off = np.mod(a - at + np.pi, 2 * np.pi) - np.pi
            near = np.exp(-((off / (wide * 5)) ** 2))
            side = np.sign(off[:, :1]) if off.shape[1] > 1 else np.sign(off)
            a = a + (side * np.sqrt(off**2 + room**2) - off) * near
        return a

    colour = np.zeros((n, n, 3), np.float32)
    back = 0.5 + 0.30 * f(turn, t, 26, 1.4) + 0.22 * f(turn, t, 90, 2.5)
    colour[:] = mix(C["deep"] * 0.42, C["deep"] * 0.95, np.clip(back, 0, 1))
    high, cover = np.zeros((n, n), np.float32), np.zeros((n, n), np.float32)
    sheet = X, Y, colour, high, cover

    def layer(many, wide, begin, end, much, level, strong, tone, dent, own, inner=1.0, points=46):
        """begin, end: depth at which the strands start and stop, each with its spread."""
        k = int(many * S["strands"])
        a0 = spread(k)
        order = rng.permutation(k)
        a0 = a0[order, None]
        r0 = ring_at(a0)
        b = begin[0] + r0 * begin[2] + rng.normal(0, begin[1], (k, 1))
        z = np.minimum(end[0] + rng.normal(0, end[1], (k, 1)), 1.04)
        x = np.linspace(0, 1, points)[None]
        d = np.maximum(b, -0.02) + (z - np.maximum(b, -0.02)) * x
        w = S["wander"]
        a = a0 + np.zeros_like(d)
        bend = 0.075 * f(a, d, 7, 1.2) + 0.030 * f(a, d, 19, 2.2) + 0.016 * f(a, d, 48, 3.6)
        alone = gaussian_filter1d(rng.normal(size=(k, points)), 6, axis=1) * 4 * own
        a = part(a + (bend + alone) * w * smooth(d, -0.05, 0.35), d, much)
        px, py = place(S, a, d)
        size = np.exp(rng.normal(0, 0.32, (k, 1))) * wide * S["thick"]
        taper = smooth(x, 0, 0.10) * (1 - smooth(x, 0.80, 1.0) * 0.75)
        wid = (
            size
            * (0.35 + 0.65 * taper)
            * (1 + 0.25 * f(a, d, 90, 7))
            * (0.55 + 0.45 * smooth(d, 0, 0.5))
        )
        s = strong * taper * np.clip(0.85 + 0.35 * f(a, d, 60, 3), 0.2, 1)
        own_tone = tone + S["contrast"] * (
            rng.normal(0, 0.20, (k, 1)) + 0.26 * f(a, d, 9, 1.6) + 0.18 * f(a, d, 31, 2.6)
        )
        tk = np.clip(own_tone, -0.35, 1.15)[..., None]
        col = np.where(
            tk < 0, C["mid"] + (C["mid"] - C["deep"]) * tk, C["mid"] + (C["light"] - C["mid"]) * tk
        )
        second = 1 - smooth(
            d + 0.09 * f(a, d, 13, 2) + 0.05 * f(a, d, 70, 2),
            r0 * 0.75,
            r0 * 0.75 + S["inner_width"],
        )
        warm = C["inner"] * (0.70 + 0.55 * np.clip(own_tone, -0.3, 1.2))[..., None]
        col = col + (warm - col) * (second * 0.85 * inner)[..., None]
        lay(S, sheet, px, py, wid, s, level + 0.004 * f(a, d, 40, 3), col, dent)

    # ---- from the back to the front
    layer(420, 0.0130, (0.02, 0.03, 0.0), (1.02, 0.02), 0.25, 0.000, 0.75, -0.30, 0.60, 0.010)
    layer(900, 0.0060, (0.00, 0.02, 0.0), (1.02, 0.02), 0.55, 0.006, 0.80, 0.05, 0.55, 0.012)
    layer(760, 0.0045, (0.00, 0.01, 0.0), (0.30, 0.08), 0.20, 0.010, 0.90, 0.35, 0.50, 0.004)
    layer(420, 0.0100, (0.02, 0.05, 0.9), (0.98, 0.08), 0.95, 0.014, 0.88, 0.22, 0.60, 0.016)
    layer(520, 0.0052, (-0.02, 0.05, 0.9), (0.94, 0.10), 1.05, 0.024, 0.90, 0.55, 0.50, 0.020)
    layer(210, 0.0034, (0.03, 0.08, 1.0), (0.80, 0.16), 1.10, 0.032, 0.85, 0.85, 0.40, 0.030)
    # ---- the ring: threads that run round and tie the strands together
    if S["wreath"]:
        k, points = 150, 40
        a = spread(k)[:, None] + np.linspace(0, 1, points)[None] * rng.uniform(0.10, 0.42, (k, 1))
        slope = (
            rng.choice([-1, 1], (k, 1))
            * rng.uniform(0.02, 0.16, (k, 1))
            * np.linspace(-1, 1, points)[None]
        )
        d = (
            ring_at(a)
            * (
                1
                + 0.16 * rng.normal(size=(k, 1))
                + 0.30 * f(a, a * 0 + rng.uniform(0, 1, (k, 1)), 60, 9)
            )
            + slope
        )
        px, py = place(S, part(a + 0.03 * f(a, d, 90, 3), d, 0.5), np.maximum(d, 0.03))
        s = (
            np.sin(np.linspace(0, np.pi, points))[None] ** 0.7
            * np.clip(0.55 + 0.6 * f(a, d, 12, 2), 0.1, 1)
            * 0.75
            * S["wreath"]
        )
        col = mix(C["mid"], C["light"], np.clip(0.55 + 0.4 * f(a, d, 25, 2), 0, 1))
        lay(
            S,
            sheet,
            px,
            py,
            0.0048 * (1 + 0.5 * f(a, d, 70, 3)) * S["thick"],
            s,
            d * 0 + 0.026,
            col,
            0.55,
        )
    # ---- dark net (reptile): the borders between scattered points, bent by noise
    if S["net"]:
        line = np.zeros_like(t)
        bx, by = (0.022 * f(turn, t, 34, 5) + 0.010 * f(turn, t, 90, 11) for _ in range(2))
        for cell, wide, much in ((0.150, 0.0085, 1.0), (0.062, 0.0040, 0.55)):
            tree = cKDTree(rng.uniform(-1.1, 1.1, (int((2.2 / cell) ** 2), 2)))
            q = tree.query(np.stack([X + bx, Y + by], -1).reshape(-1, 2)[::1], 2, workers=6)[0]
            gap = (q[:, 1] - q[:, 0]).reshape(t.shape)
            line = np.maximum(line, much * (1 - smooth(gap, wide * 0.4, wide * 2.2)))
        line = (
            line * smooth(t, 0.12, 0.55) * np.clip(0.75 + 0.6 * f(turn, t, 8, 2), 0, 1) * S["net"]
        )
        colour[:] = mix(colour, C["deep"] * 0.35, line * 0.85)
        high -= (line * 0.012).astype(np.float32)
    return colour, high, f, rng


# ---------------------------------------------------------------- vessels
@njit(cache=False)
def _walk(x, y, a, step, wind, pull, stop):
    """A path that goes the way `a`, winds, is drawn towards the iris, and turns aside before it."""
    m = len(wind)
    px, py = np.full(m, np.nan), np.full(m, np.nan)
    for i in range(m):
        px[i], py[i] = x, y
        r = np.sqrt(x * x + y * y)
        if r < stop:
            break
        to = np.arctan2(-y, -x)
        d = np.mod(to - a + np.pi, 2 * np.pi) - np.pi
        a += d * pull * step * (1.0 if r > stop + 0.35 else -1.2)
        x += np.cos(a + wind[i]) * step
        y += np.sin(a + wind[i]) * step
    return px, py


def vessels(S, C, sheet, rng):
    far = float(warp(S, np.array(0.985 / S["share"]), True))
    paths = []  # x, y, half width, strength, colour, layer
    step = 0.014

    def wound(m, wave, much):
        """Bends whose length follows the width: thick vessels swing wide, thin ones shiver."""
        a = gaussian_filter1d(rng.normal(size=m + 1), wave / step, mode="nearest") * np.sqrt(
            wave / step * 3.545
        )
        b = gaussian_filter1d(rng.normal(size=m + 1), wave / step * 0.36, mode="nearest") * np.sqrt(
            wave / step * 1.28
        )
        return (a * 0.75 + b * 0.45)[:m] * much

    def grow(x, y, a, wide, reach, strong, tint, kind, depth):
        m = max(int(reach / step), 6)
        px, py = _walk(
            x,
            y,
            a,
            step,
            wound(m, 0.030 + wide * 4.0, 0.60 if kind else 0.30),
            0.55 if kind else 0.9,
            1.06 + rng.uniform(0, 0.16),
        )
        k = np.linspace(0, 1, m)
        r = np.hypot(px, py)
        w = wide * (1 - 0.62 * k) * (1 + 0.16 * gaussian_filter1d(rng.normal(size=m), 6) * 4)
        s = (
            strong
            * (1 - k**2.2)
            * smooth(r, 1.02, 1.28)
            * np.clip(1 + 0.22 * gaussian_filter1d(rng.normal(size=m), 9) * 5, 0.3, 1.2)
        )
        paths.append((px, py, w, s, tint, kind))
        live = int(np.isfinite(px).sum())
        if depth and live > 12:
            for at in np.sort(rng.integers(live // 10, live - 2, rng.integers(2, 6))):
                turn = np.arctan2(
                    py[min(at + 1, live - 1)] - py[at - 1], px[min(at + 1, live - 1)] - px[at - 1]
                )
                if np.isfinite(turn):
                    grow(
                        px[at],
                        py[at],
                        turn + rng.choice([-1, 1]) * rng.uniform(0.35, 0.95),
                        w[at] * rng.uniform(0.50, 0.80),
                        reach * (1 - k[at] * 0.6) * rng.uniform(0.35, 0.75),
                        s[at] * rng.uniform(0.7, 1.0),
                        tint * rng.uniform(0.92, 1.08),
                        kind,
                        depth - 1,
                    )

    def colour():
        k = rng.random(3) ** 1.3
        c = C["fresh"] + (C["old"] - C["fresh"]) * k[0] * 0.8
        return c + (C["faded"] - c) * k[1] * 0.45

    trees = int(S["veins"])
    for i in range(trees):
        side = rng.random() < 0.72  # most enter at the corners, the rest under the lids
        a = rng.choice([0, np.pi]) + rng.normal(0, 0.40) if side else rng.uniform(0, 2 * np.pi)
        r = far * (rng.uniform(0.80, 0.98) if side else rng.uniform(0.60, 0.98))
        deep = i < trees * 0.30
        wide = (
            np.exp(rng.normal(0, 0.38))
            * (0.030 if deep else 0.0175)
            * S["vein_width"]
            * (1 if side else 0.75)
        )
        tint = C["old"] * 0.85 + np.array([0.02, 0.02, 0.07]) if deep else colour()
        grow(
            r * np.cos(a),
            r * np.sin(a),
            a + np.pi + rng.normal(0, 0.45),
            wide,
            rng.uniform(0.75, 1.35) * (far - 1.0),
            rng.uniform(0.35, 0.60) if deep else rng.uniform(0.55, 1.0),
            tint,
            0 if deep else 1,
            1 if deep else 3,
        )
    # ---- capillaries: they leave a vessel at any place and wander off
    roots = [p for p in paths if p[5]]
    for _ in range(int(S["capillaries"]) if roots else 0):
        p = roots[rng.integers(len(roots))]
        at = rng.integers(0, max(np.isfinite(p[0]).sum(), 1))
        m = int(rng.uniform(0.12, 0.60) / step)
        px, py = _walk(
            p[0][at], p[1][at], rng.uniform(0, 2 * np.pi), step, wound(m, 0.030, 0.9), 0.5, 1.03
        )
        k = np.linspace(0, 1, m)
        r = np.hypot(px, py)
        paths.append(
            (
                px,
                py,
                rng.uniform(0.0038, 0.0070) * (1 - 0.4 * k),
                rng.uniform(0.18, 0.55) * (1 - k**3) * smooth(r, 1.02, 1.25),
                colour(),
                2,
            )
        )
    # ---- laid from the deep ones to the fine ones
    much = min(0.45 + 0.65 * S["blood"], 1.0)
    for kind in (0, 2, 1):
        for px, py, w, s, tint, which in paths:
            if which == kind:
                lay(
                    S,
                    sheet,
                    px[None],
                    py[None],
                    w[None],
                    s[None] * much,
                    0 * w[None],
                    np.tile(tint, (1, len(px), 1)),
                    0.15,
                    False,
                )
        if kind == 0:  # the deep ones lie under a milky skin
            q = 5 * len(sheet[0]) / 2048
            sheet[2][:] = cv2.GaussianBlur(sheet[2], (0, 0), q)
            sheet[3][:] = cv2.GaussianBlur(sheet[3], (0, 0), q * 1.6) * 0.5


def white(S, C, X, Y, n, rng, blob):
    r = np.hypot(X, Y)
    far = float(warp(S, np.array(0.985 / S["share"]), True))
    grow = warp(S, r, True) / np.maximum(r, 1e-6)
    PX, PY = (X * grow).astype(np.float32), (Y * grow).astype(np.float32)
    arc = r * grow

    def noise(size, k):
        """Noise measured along the ball, not in the picture. size in units of the iris."""
        g = Q.normal(size=(int(2.2 * far / size) + 8,) * 2).astype(np.float32)
        at = [((p + far * 1.05) / size + 3 + k).astype(np.float32) for p in (PX, PY)]
        return cv2.remap(g, *at, cv2.INTER_CUBIC, borderMode=cv2.BORDER_REPLICATE) * 0.72

    Q = np.random.default_rng(S["seed"] + 7)
    N = {s: noise(s, 0.3) for s in (0.9, 0.4, 0.17, 0.07, 0.03, 0.014)}
    corner = (
        smooth(np.hypot(PX, 0.30 * PY) + 0.20 * N[0.9] + 0.10 * N[0.4], 1.25, far * 0.80) ** 1.2
    )
    c = (
        C["white"]
        * (1 + 0.050 * N[0.9] + 0.035 * N[0.4] + 0.022 * N[0.17] + 0.016 * N[0.07])[..., None]
    )
    fat = smooth(
        N[0.4] * 0.5
        + N[0.17] * 0.35
        + 1.5 * np.exp(-(((np.abs(PX) - 1.45) / 0.32) ** 2) - (PY / 0.42) ** 2)
        - 0.35,
        0.0,
        1.2,
    )
    c = mix(
        c, c * np.array([0.99, 0.91, 0.72]), fat * S["age"] * 0.6
    )  # yellow fat beside the iris and in patches
    c = mix(
        c, c * np.array([0.88, 0.93, 1.00]), smooth(-N[0.4] - 0.4 * N[0.17], 0.0, 1.2) * 0.55
    )  # where the dark coat shows through
    c = mix(
        c,
        c * np.array([1.0, 0.78, 0.74]),
        smooth(N[0.17] * 0.4 + N[0.9] * 0.7 + N[0.07] * 0.25, -0.7, 1.6)
        * (0.20 + 0.45 * S["blood"]),
    )
    c = mix(c, C["corner"] * (1 + 0.08 * N[0.17])[..., None], corner * (0.55 + 0.35 * S["blood"]))
    colour = c.astype(np.float32)
    high, cover = np.zeros((n, n), np.float32), np.zeros((n, n), np.float32)
    vessels(S, C, (PX, PY, colour, high, cover), rng)
    flush = cv2.GaussianBlur(cover, (0, 0), 14 * n / 2048)
    colour = mix(
        colour,
        colour * np.array([1.0, 0.70, 0.66]),
        np.clip(flush * 1.3, 0, 1) * (0.25 + 0.45 * S["blood"]),
    )
    colour = colour * (1 - 0.22 * np.exp(-(((arc - 1.0) / 0.11) ** 2)))[..., None]
    relief = high * 0.45 + 0.0050 * N[0.17] + 0.0022 * N[0.07] + 0.0008 * N[0.03] + 0.0100 * N[0.4]
    rough = 0.17 + 0.05 * N[0.17] + 0.03 * N[0.07] - 0.04 * cover
    return colour, relief, rough


# ---------------------------------------------------------------- the set
def make(settings, size=1024):
    S = {**PLAIN, **settings}
    n, rng = size * 2, np.random.default_rng(S["seed"])
    names = (
        "deep",
        "mid",
        "light",
        "inner",
        "rim",
        "hole",
        "white",
        "corner",
        "fresh",
        "old",
        "faded",
    )
    C = {k: np.array(S[k], float) / 255 for k in names}
    g = (((np.arange(n) + 0.5) / n * 2 - 1) / S["share"]).astype(np.float32)
    X, Y = np.meshgrid(g, -g)
    px = n / 2048
    blob = [soft(rng, n, s) for s in (0.11, 0.04, 0.014, 0.004)]
    bend = 0.010 * blob[0] + 0.003 * blob[1]
    X1, Y1 = X * (1 + bend), Y * (1 + bend)  # no edge of an eye is a true circle
    r = np.hypot(X1, Y1)
    turn, t = space(S, X1, Y1)
    c, high, f, irng = iris(S, C, X1, Y1, turn, t)
    # ---- over the strands: hair, slow changes, furrows, spots
    fine = 0.5 * f(turn + 0.02 * f(turn, t, 40, 3), t, 420, 4) + 0.4 * f(turn, t, 230, 3)
    c = (
        c
        * (1 + 0.09 * fine + 0.12 * f(turn, t, 4, 1.4) + 0.08 * blob[0] + 0.05 * blob[2])[..., None]
    )
    warm = smooth(f(turn, t, 5, 1.6) * 0.7 + f(turn, t, 13, 3) * 0.45, -0.1, 1.0) * S["mottle"]
    c = mix(c, c * (C["inner"] / max(C["inner"].max(), 0.01) * 0.6 + 0.5), warm)
    furrow = np.zeros_like(t)
    for k, at in enumerate((0.60, 0.72, 0.83, 0.91)):
        wave = at + 0.030 * f(turn, t * 0, 6 + k, 1) + 0.008 * f(turn, t * 0, 31, 1)
        furrow += np.exp(-(((t - wave) / 0.022) ** 2)) * smooth(
            f(turn, t * 0, 5 + k, 1), -0.25, 0.6
        )
    c = c * (1 - 0.30 * S["furrows"] * furrow)[..., None]
    high = high - 0.010 * S["furrows"] * furrow
    for _ in range(int(S["flecks"])):
        a, d, wide = (
            irng.uniform(0, 2 * np.pi),
            irng.uniform(0.25, 0.85),
            irng.uniform(0.018, 0.060),
        )
        x, y = place(S, np.array(a), np.array(d))
        q = (
            np.hypot(X1 - x, Y1 - y) / wide
            + 0.9 * blob[2]
            + 0.5 * blob[3]
            + 0.7 * f(turn, t, 150, 5)
        )
        c = mix(
            c, c * (C["deep"] * 0.7 + 0.12), (1 - smooth(q, 0.2, 1.7)) * irng.uniform(0.45, 0.85)
        )
    # ---- dark soft edge, uneven, longer where a strand carries it
    w = S["rim_width"] * (
        1 + 0.30 * f(turn, t, 5, 1.2) + 0.22 * f(turn, t, 40, 1.5) + 0.16 * f(turn, t, 130, 2)
    )
    dark = smooth(r, 1 - w * 2.0, 1.0) ** 1.6 * 0.88
    c = mix(c, C["rim"], dark)
    # ---- pupil: uneven edge, its dark beads, and the lumps of animals with a level pupil
    z = t * 0
    uneven = S["ragged"] * (
        1.2 * f(turn, z, 9, 1) + 1.0 * f(turn, z, 27, 1) + 0.8 * f(turn, z, 80, 1)
    )
    bead = S["ruff"] * np.clip(0.75 + 0.7 * f(turn, z, 64, 1) + 0.5 * f(turn, z, 120, 1), 0.15, 1.8)
    t0 = t - uneven
    ruff = 1 - smooth(t0, bead * 0.55, bead * 1.5)
    c = mix(c, C["rim"] * (0.85 + 0.5 * f(turn, t, 90, 14))[..., None], ruff * 0.92)
    c = c * (1 - 0.35 * np.exp(-np.maximum(t0, 0) / 0.06))[..., None]
    high = high + 0.020 * ruff * smooth(t0, -0.005, bead * 0.5)
    hole = 1 - smooth(t0, -0.010, 0.012)
    if S["granules"]:
        lump = np.zeros_like(t)
        for _ in range(int(S["granules"])):
            above = irng.random() < 0.66
            a = (np.pi / 2 if above else -np.pi / 2) + irng.normal(0, 0.52)
            wide = irng.uniform(0.020, 0.052) * (1.15 if above else 0.8)
            x, y = place(S, np.array(a), np.array(irng.normal(-0.02 if above else 0.01, 0.045)))
            q = (
                ((X1 - x) ** 2 + ((Y1 - y) * irng.uniform(0.8, 1.2)) ** 2) / wide**2
                + 0.60 * blob[3]
                + 0.45 * blob[2]
            )
            lump = np.maximum(lump, np.sqrt(np.clip(1 - q, 0, 1)) * wide)
        on = smooth(lump, 0.0, 0.010)
        c = mix(
            c,
            (C["rim"] * 1.2 + C["deep"] * 0.30)
            * (1 + 0.30 * blob[3] + 0.20 * blob[2])[..., None]
            * (0.55 + 11 * lump)[..., None],
            on,
        )
        high = np.where(on > 0.5, lump * 1.3 + 0.03, high)
        hole = hole * (1 - on)
    c = mix(c, C["hole"], hole)
    # ---- white, and the soft seam where it runs over the edge of the iris
    w_colour, relief, w_rough = white(S, C, X, Y, n, rng, blob)
    seat = 1 - smooth(
        r + 0.012 * f(turn, t, 24, 2) + 0.010 * f(turn, t, 90, 2) + 0.008 * blob[2], 0.925, 1.065
    )
    colour = mix(w_colour, c, seat)
    # ---- relief, occlusion, gloss
    bed = np.where(hole > 0.5, 0, high) * 0.45 * (1 - dark)
    tall = gaussian_filter(bed * seat + relief * 0.30 * (1 - seat), 1.1 * px)
    dy, dx = np.gradient(tall, 2 / S["share"] / n)
    if S[
        "share"
    ]:  # the white is drawn together, so its slopes are steeper in the picture than on the ball
        pull = np.gradient(warp(S, g[n // 2 :]), g[n // 2 :])
        pull = np.interp(np.hypot(X, Y), g[n // 2 :], pull)
        dx, dy = dx * np.minimum(pull, 1), dy * np.minimum(pull, 1)
    N = np.stack([-dx, dy, np.ones_like(dx)], -1)
    N /= np.linalg.norm(N, axis=-1, keepdims=True)
    lower = gaussian_filter(high, 7 * px) - high
    occ = 1 - seat * np.clip(lower * 26, 0, 0.55) * (1 - hole)
    rough = 0.055 * seat + w_rough * (1 - seat)

    def down(m):
        m = cv2.resize(m.astype(np.float32), (size, size), interpolation=cv2.INTER_AREA)
        return (np.clip(m, 0, 1) * 255).round().astype(np.uint8)

    return {
        "colour": down(colour),
        "normal": down(N * 0.5 + 0.5),
        "orm": down(np.stack([occ, rough, np.clip(bed / 0.03, 0, 1) * seat], -1)),
        "height": down(tall / 0.04),
    }, S
