# ruff: noqa: E501, E741
"""One set of eye maps, 1024 x 1024, seen from the front, pupil in the middle: colour, normal, and occlusion/roughness/metal (ORM).
The iris is layered noise in the space (turn, depth), depth 0 at the pupil and 1 at the rim, stretched along the depth and pushed sideways by slower
noise, so that its strands wander, meet and part. No line is drawn in it. A dark leaf lies at the back, a paler one with openings in front of it.
No light is painted in. The other eye uses the same set turned by half a turn, so left and right are never mirror images.
Lengths in units of the iris: 1 = its edge. The picture reaches 1 / share of that on each side."""

import cv2
import numpy as np
from scipy.ndimage import gaussian_filter, gaussian_filter1d


def smooth(x, a, b):
    return (lambda t: t * t * (3 - 2 * t))(np.clip((x - a) / (b - a), 0, 1))


def mix(a, b, k):
    return a + (b - a) * (k if np.ndim(k) < 2 else k[..., None])


PUPIL = {
    "round": (0.30, 0.30, 2.0),
    "level": (0.52, 0.20, 3.4),
    "slit": (0.115, 0.74, 1.55),
}  # half width, half height, roundness (2 = ellipse, more = bar, less = pointed)

PLAIN = dict(
    pupil="round",
    open=1.0,
    share=0.66,
    seed=1,
    deep=(60, 34, 18),
    mid=(140, 90, 45),
    light=(214, 170, 104),
    inner=(150, 84, 34),
    rim=(30, 18, 14),
    hole=(5, 4, 4),  # back leaf, front leaf, its crests, zone round the pupil, dark edge
    white=(206, 192, 172),
    corner=(176, 118, 100),
    vein=(150, 52, 44),
    strands=0.75,
    crypts=12,
    mottle=0.35,
    collar=0.30,
    rim_width=0.16,
    fringe=0.0,  # fringe: the dark folds at the pupil of llama, goat and horse
    blood=0.35,
    age=0.35,
)


class Field:
    """Noise of about -1 to 1 that is periodic in the turn."""

    def __init__(self, seed):
        self.rng = np.random.default_rng(seed)

    def __call__(self, turn, depth, around, along):
        around = int(around)
        rows = int(np.ceil(along * 1.6)) + 8
        g = np.pad(
            self.rng.normal(size=(rows, around)).astype(np.float32), ((0, 0), (4, 4)), mode="wrap"
        )
        x = np.mod(turn / (2 * np.pi), 1) * around + 4
        y = np.clip((depth + 0.3) * along + 3, 0, rows - 1)
        return (
            cv2.remap(
                g,
                x.astype(np.float32),
                y.astype(np.float32),
                cv2.INTER_CUBIC,
                borderMode=cv2.BORDER_REPLICATE,
            )
            * 0.72
        )


def soft(rng, n, sigma):
    """Even noise, blobs of `sigma` of the picture's width."""
    small = max(16, min(n, int(6 / sigma)))
    q = gaussian_filter(rng.normal(size=(small, small)), sigma * small, mode="wrap")
    return cv2.resize((q / q.std() / 2).astype(np.float32), (n, n), interpolation=cv2.INTER_CUBIC)


def space(S, X, Y):
    """Turn and depth of every place: outlines that pass from the pupil's shape to the circle of the rim. Depth below 0 is the hole."""
    a, b, p = PUPIL[S["pupil"]]
    a, b = a * S["open"], b * (S["open"] if S["pupil"] == "round" else 1)
    ax, ay = (np.abs(v).astype(np.float32) + 1e-6 for v in (X, Y))

    def shape(t):
        k = np.maximum(t, 0)
        near = np.maximum(
            1 + np.minimum(t, 0) * 1.2, 0.02
        )  # inside the hole: the same outline, smaller
        return (
            (a + (1 - a) * k) * near,
            (b + (1 - b) * k) * near,
            p + (2 - p) * np.minimum(k * 1.4, 1),
        )

    lo, hi = np.full(X.shape, -0.8, np.float32), np.full(X.shape, 2.4, np.float32)
    for _ in range(16):
        t = (lo + hi) / 2
        A, B, q = shape(t)
        out = (ax / A) ** q + (ay / B) ** q > 1
        lo, hi = np.where(out, t, lo), np.where(out, hi, t)
    A, B, q = shape(t)
    return np.arctan2(np.sign(Y) * (ay / B) ** (q / 2), np.sign(X) * (ax / A) ** (q / 2)), t


def iris(S, X, Y, n):
    f = Field(S["seed"])
    rng = np.random.default_rng(S["seed"] + 100)
    turn, t = space(S, X, Y)
    # ---- crypts: soft lens-shaped hollows; the strands bend round them
    hollow = np.zeros_like(t)
    push = np.zeros_like(t)
    ragged = f(turn, t, 46, 5) * 0.34 + f(turn, t, 110, 8) * 0.24 + f(turn, t, 240, 6) * 0.16
    c = S["crypts"]
    turns = (np.arange(c) + rng.uniform(-0.42, 0.42, c)) * 2 * np.pi / max(c, 1) + rng.uniform(0, 7)
    for a in turns:
        at, long, wide = (
            S["collar"] + rng.uniform(0.06, 0.34),
            rng.uniform(0.10, 0.22),
            rng.uniform(0.030, 0.085),
        )
        d = np.mod(turn - a - 0.06 * f(turn, t, 9, 3) + np.pi, 2 * np.pi) - np.pi
        s = (t - at) / long
        room = np.exp(-s * s * 1.1)
        push += np.tanh(d / wide) * np.exp(-((d / wide / 2.4) ** 2)) * wide * 0.6 * room
        q = np.sqrt((d / wide) ** 2 + s * s) + ragged
        hollow = np.maximum(hollow, (1 - smooth(q, 0.0, 1.35)) * rng.uniform(0.35, 0.85))
    # ---- sideways wander
    way = (
        turn
        - push
        + 0.050 * f(turn, t, 7, 1.3)
        + 0.018 * f(turn, t, 19, 2.0)
        + 0.010 * f(turn, t, 47, 3.4)
        + 0.006 * f(turn, t, 120, 7)
    )

    def ridge(q):
        return 1 - np.minimum(
            np.abs(q) * 1.45, 1
        )  # noise folded at its middle: crests that meet and part

    front = sum(
        w * ridge(f(way, t, m, k))
        for w, m, k in ((0.17, 40, 1.4), (0.27, 88, 1.9), (0.30, 170, 2.6), (0.26, 300, 3.6))
    )
    front = front + sum(
        w * f(way, t, m, k)
        for w, m, k in (
            (0.13, 24, 1.2),
            (0.12, 58, 1.8),
            (0.12, 130, 2.4),
            (0.12, 250, 3.2),
            (0.10, 420, 4.0),
        )
    )
    back = 0.5 + sum(
        w * f(way + 0.02, t, m, k)
        for w, m, k in ((0.20, 22, 1.1), (0.20, 60, 1.7), (0.20, 140, 2.4), (0.17, 290, 3.2))
    )
    # ---- the ring where the front leaf ends: a change, not a line
    edge = S["collar"] * (
        1
        + 0.24 * f(turn, t * 0, 7, 1)
        + 0.20 * f(turn, t * 0, 21, 1)
        + 0.26 * f(way, t, 60, 1.5)
        + 0.22 * f(way, t, 150, 2.0)
    )
    outer = smooth(t, edge - 0.11, edge + 0.20)
    ring = np.exp(-(((t - edge - 0.02) / 0.060) ** 2)) * np.clip(
        0.62 + 0.55 * f(turn, t, 15, 2), 0, 1
    )
    # ---- how much of the front leaf there is
    thick = (
        0.74
        + 0.22 * f(turn, t, 6, 1.1)
        + 0.20 * f(turn, t, 15, 1.8)
        + 0.34 * ring
        - 0.30 * (1 - outer)
        - 0.10 * smooth(t, 0.62, 1.0)
    )
    cover = smooth(front + (thick - 0.5) * 0.75, 0.10, 1.02)
    cover = cover * (1 - hollow * 0.88)
    furrow = (
        np.clip(np.sin((t + 0.025 * f(turn, t, 5, 2) + 0.012 * f(turn, t, 17, 3)) * 47), 0, 1) ** 3
        * smooth(t, 0.52, 0.66)
        * (1 - smooth(t, 0.84, 0.95))
        * np.clip(0.4 + f(turn, t, 6, 3), 0, 1)
    )
    return dict(
        turn=turn,
        t=t,
        way=way,
        front=front,
        back=np.clip(back, 0, 1),
        cover=cover,
        hollow=hollow,
        outer=outer,
        ring=ring,
        furrow=furrow,
        f=f,
    )


def vessels(S, n, rng):
    """Few vessels, two sizes, from the corners inwards, gone before the iris. Laid down as soft density, not as lines."""
    far = 1 / S["share"]
    big, small = np.zeros((n, n), np.float32), np.zeros((n, n), np.float32)

    def walk(im, x, y, a, reach, power, depth):
        m = int(reach / 0.0012)
        turn = (
            a
            + np.cumsum(gaussian_filter1d(rng.normal(size=m), 30)) * 0.035
            + gaussian_filter1d(rng.normal(size=m), 40) * 2.6
        )
        px, py = x + np.cumsum(np.cos(turn)) * 0.0012, y + np.cumsum(np.sin(turn)) * 0.0012
        r = np.hypot(px, py)
        w = (
            power
            * (1 - np.linspace(0, 1, m) ** 1.6)
            * smooth(r, 1.10, 1.34)
            * (0.75 + 0.5 * gaussian_filter1d(rng.normal(size=m), 30) * 5)
        )
        i, j = ((1 - py / far) / 2 * n).astype(int), ((1 + px / far) / 2 * n).astype(int)
        ok = (i >= 0) & (j >= 0) & (i < n) & (j < n)
        np.add.at(im, (i[ok], j[ok]), np.maximum(w[ok], 0))
        for _ in range(rng.integers(1, 4) if depth else 0):
            k = rng.integers(m // 8, m)
            walk(
                small,
                px[k],
                py[k],
                turn[k] + rng.choice([-1, 1]) * rng.uniform(0.3, 0.8),
                reach * rng.uniform(0.3, 0.6),
                power * 0.7,
                depth - 1,
            )

    for im, many, power in ((big, 5 + 9 * S["blood"], 1.0), (small, 14 + 30 * S["blood"], 0.8)):
        for _ in range(int(many)):
            a = rng.choice([0, np.pi]) + rng.normal(0, 0.42)
            r = far * rng.uniform(0.93, 1.05)
            walk(
                im,
                r * np.cos(a),
                r * np.sin(a),
                a + np.pi + rng.normal(0, 0.5),
                rng.uniform(0.25, 0.7),
                power * rng.uniform(0.4, 1.0),
                2,
            )
    px = n / 2048

    def body(q, s, k):
        return 1 - np.exp(-gaussian_filter(q, s * px) * s * px * k)

    return body(small, 1.7, 0.95), body(big, 3.6, 0.75), body(big + 0.6 * small, 16.0, 0.10)


def make(settings, size=1024):
    S = {**PLAIN, **settings}
    n, rng = size * 2, np.random.default_rng(S["seed"])
    C = {
        k: np.array(S[k], float) / 255
        for k in ("deep", "mid", "light", "inner", "rim", "hole", "white", "corner", "vein")
    }
    g = (((np.arange(n) + 0.5) / n * 2 - 1) / S["share"]).astype(np.float32)
    X, Y = np.meshgrid(g, -g)
    blob = [soft(rng, n, s) for s in (0.11, 0.04, 0.014, 0.004, 0.0016)]
    bend = 0.006 * blob[0] + 0.001 * blob[1]
    X1, Y1 = X * (1 + bend), Y * (1 + bend)  # no edge of an eye is a true circle
    r = np.hypot(X1, Y1)
    I = iris(S, X1, Y1, n)
    t, f, turn, cover, hollow, outer, ring = (
        I[k] for k in ("t", "f", "turn", "cover", "hollow", "outer", "ring")
    )
    px = n / 2048
    # ---- back leaf: dark, full of colour
    b = I["back"]
    c = mix(C["deep"] * 0.50, C["deep"] * 1.05 + C["mid"] * 0.22, b)
    c = mix(c, C["inner"] * (0.45 + 0.75 * b[..., None]), (1 - outer) * 0.85)
    c = mix(c, C["deep"] * 0.30, hollow * 0.72)
    under = gaussian_filter(cover, 9 * px)
    c = (
        c * (1 - 0.38 * under * (1 - cover))[..., None]
    )  # the front leaf shuts out some light round its strands
    # ---- front leaf: paler and softer
    crest = np.clip(I["front"] - 0.16, 0, 1.2)
    k = smooth(crest + 0.20 * f(turn, t, 5, 1.2) + 0.10 * ring, 0.30, 1.0)
    tone = mix(C["mid"] * 0.80, C["light"], k * S["strands"])
    warm = smooth(f(turn, t, 5, 1.6) * 0.7 + f(turn, t, 13, 3) * 0.45, -0.1, 1.0) * S["mottle"]
    tone = mix(tone, tone * (C["inner"] / max(C["inner"].max(), 0.01) * 0.55 + 0.5), warm)
    tone = mix(tone, C["inner"] * (0.62 + 0.62 * k[..., None]), (1 - outer) * 0.78)
    tone = mix(tone, (C["light"] * 0.6 + C["mid"] * 0.5), ring * 0.55)
    c = mix(c, tone, gaussian_filter(cover, 0.9 * px) * 0.90)
    # ---- slow changes over all of it
    c *= (1 + 0.13 * f(turn, t, 4, 1.4) + 0.10 * blob[0] + 0.05 * blob[1] + 0.035 * blob[3])[
        ..., None
    ]
    c *= (1 - 0.10 * I["furrow"])[..., None]
    fleck = (
        smooth(blob[2] * 0.8 + blob[1] * 0.4, 0.85, 1.5) * S["mottle"] * 0.75 * smooth(t, 0.1, 0.3)
    )
    c = mix(c, C["deep"] * 0.8, fleck)
    fine = (
        0.55 * f(I["way"], t, 330, 3)
        + 0.45 * f(I["way"], t, 520, 4.5)
        + 0.35 * f(I["way"], t, 190, 2.4)
    )  # the hair of every leaf
    c *= (1 + 0.17 * fine * (1 - 0.5 * hollow))[..., None]
    # ---- dark soft edge
    w = S["rim_width"] * (
        1
        + 0.16 * f(turn, t, 9, 1.2)
        + 0.16 * f(I["way"], t, 90, 1.5)
        + 0.14 * f(I["way"], t, 220, 2)
    )
    dark = smooth(r, 1 - w * 2.1, 1.0) ** 1.35 * 0.90
    c = mix(c, C["rim"], dark)
    c = c * (1 - 0.42 * np.exp(-np.maximum(t, 0) / 0.035))[..., None]  # brown bead at the hole
    grain = 0.006 * f(I["way"], t, 170, 5) + 0.008 * f(I["way"], t, 60, 3)
    if S["fringe"]:  # folds that hang into the hole, more above than below
        lobe = (
            np.clip(0.55 + 0.9 * f(turn, t * 0, 26, 1) + 0.45 * f(turn, t * 0, 57, 1), 0, 1.6)
            * np.where(Y1 > 0, 1.0, 0.45)
            * smooth(np.abs(np.sin(turn)), 0.35, 0.8)
        )
        t_hole = t + S["fringe"] * lobe
        folds = (
            smooth(t_hole, -0.01, 0.05)
            * (1 - smooth(t, 0.03, 0.14 + 0.05 * lobe))
            * smooth(lobe, 0.05, 0.5)
        )
        c = mix(
            c, C["rim"] * (0.95 + 0.5 * f(turn, t, 40, 8) + 0.4 * blob[2])[..., None], folds * 0.9
        )
    else:
        t_hole = t
    hole = 1 - smooth(t_hole + grain, -0.014, 0.020)
    c = mix(c, C["hole"], hole)
    # ---- white
    small, big, flush = vessels(S, n, rng)
    side = np.hypot(X, 0.35 * Y) - 0.16 * np.abs(Y) + 0.10 * blob[0] + 0.05 * blob[1]
    corner = smooth(side, 0.55, 1 / S["share"] * 1.22) ** 1.5
    white = (
        C["white"]
        * (1 + 0.040 * blob[0] + 0.026 * blob[1] + 0.016 * blob[2] + 0.012 * blob[3])[..., None]
    )
    white = mix(
        white,
        white * np.array([0.97, 0.88, 0.70]),
        smooth(blob[1] * 0.5 + blob[0] * 0.7, -0.9, 1.7) * S["age"],
    )
    white = mix(
        white,
        white * np.array([0.97, 0.87, 0.83]),
        smooth(blob[2] * 0.6 + blob[1] * 0.5 + blob[3] * 0.2, -0.8, 1.6)
        * (0.25 + 0.5 * S["blood"]),
    )
    white = mix(white, C["corner"], corner * (0.62 + 0.3 * S["blood"]))
    white = mix(white, white * np.array([1.0, 0.72, 0.66]), flush * (0.35 + 0.45 * S["blood"]))
    white = white * (1 - 0.20 * np.exp(-(((r - 0.98) / 0.13) ** 2)))[..., None]
    white = mix(white, C["vein"] * np.array([0.92, 1.0, 1.2]), big * (0.24 + 0.30 * S["blood"]))
    white = mix(white, C["vein"], small * (0.30 + 0.34 * S["blood"]))
    seat = 1 - smooth(
        r + 0.006 * blob[1] + 0.006 * blob[2] + 0.006 * f(I["way"], t, 90, 2), 0.940, 1.045
    )  # the white covers the edge of the iris bit by bit
    colour = mix(white, c, seat)
    colour = colour * (1 + 0.012 * blob[4])[..., None]
    # ---- relief below the cornea, occlusion, gloss
    bed = (
        gaussian_filter(cover, 1.6 * px) * 0.55
        + 0.35 * ring
        + 0.25 * outer
        - 0.55 * hollow
        - 0.25 * I["furrow"]
    )
    bed = np.where(hole > 0.5, 0, bed) * seat * (1 - dark)
    high = gaussian_filter(
        bed * 0.0060
        + (0.0016 * big + 0.0008 * small + 0.0012 * blob[1] + 0.0005 * blob[2]) * (1 - seat),
        1.8 * px,
    )
    dy, dx = np.gradient(high, 2 / S["share"] / n)
    N = np.stack([-dx, dy, np.ones_like(dx)], -1)
    N /= np.linalg.norm(N, axis=-1, keepdims=True)
    occ = 1 - seat * np.clip(0.42 * hollow + 0.22 * (1 - cover) * under, 0, 0.5)
    rough = 0.055 * seat + (0.21 + 0.035 * blob[2] + 0.03 * blob[1] - 0.03 * big) * (1 - seat)

    def down(m):
        return (
            (
                np.clip(
                    cv2.resize(m.astype(np.float32), (size, size), interpolation=cv2.INTER_AREA),
                    0,
                    1,
                )
                * 255
            )
            .round()
            .astype(np.uint8)
        )

    return {
        "colour": down(colour),
        "normal": down(N * 0.5 + 0.5),
        "orm": down(np.stack([occ, rough, np.zeros_like(rough)], -1)),
        "height": down(high / 0.006 * 0.8 + 0.1),
    }, S
