# ruff: noqa: E501
"""The pieces of one eye, fitted to a head that exists: a smooth ball with its cornea, the shade that the lids throw on it, and the wet edge
(a line of tears and flesh between lid and ball). The head is only read. Where the lids lie is found with rays from the middle of the ball."""

import numpy as np
from eye_draw import FLOOR, KEY, SKY, Part, Rays, dot, sat, shine, smooth, texture, to_linear, unit
from scipy.ndimage import gaussian_filter, gaussian_filter1d

AROUND, RINGS = 72, 34
LIMIT = 1.12  # up to here the picture is true to size; the white beyond it is drawn together
TIGHT = 1.3  # how much more the far white is drawn together than the near one


def warp(S, arc):
    """Length along the ball from the middle -> distance from the middle of the picture, both in units of the iris: Warp of src/eyes/shape.cpp."""
    room = 0.985 / S["share"] - LIMIT
    span = (np.radians(S["reach"]) - np.arcsin(min(LIMIT * S["iris"], 0.98))) / S["iris"]
    x = np.clip((arc - LIMIT) / span, 0, 1.0)
    return np.where(
        arc <= LIMIT, arc, LIMIT + room * (1 - np.exp(-TIGHT * x)) / (1 - np.exp(-TIGHT))
    )


def direction(yaw, pitch):
    y, p = np.radians([yaw, pitch])
    return np.array([np.sin(y) * np.cos(p), np.sin(p), np.cos(y) * np.cos(p)])


class Look:
    """How an eye takes the light: eye.hlsli of UzCatalog, its lengths scaled to this iris, and the room mirrored in the cornea."""

    def __init__(self, axis, iris, share, turned, glow=0.0):
        self.axis, self.iris, self.share, self.glow = axis, iris, share, glow
        self.side = unit(
            np.cross([0, 1.0, 0], axis)
        )  # to the right of the one who looks at the eye
        self.up = np.cross(axis, self.side)
        if turned:  # the other eye: the same picture, half a turn round
            self.side, self.up = -self.side, -self.up

    def lit(self, a, P, n, uv, _t, _o, v, light, seen, shade):
        p = (uv - 0.5) * 2 / self.share * np.array([1, -1.0])  # 1 = the edge of the iris
        r = np.linalg.norm(p, axis=1)
        inside = 1 - smooth(r, 0.93, 1.08)
        cos = dot(n, v)
        eta = 1 / 1.376
        ray = (
            -eta * v + (eta * cos - np.sqrt(np.maximum(1 - eta**2 * (1 - cos**2), 0)))[:, None] * n
        )
        deep = 0.40 * np.sqrt(sat(1 - r * r)) + 0.05
        q = (
            p
            + np.stack([ray @ self.side, ray @ self.up], 1)
            * (deep / np.maximum(-(ray @ self.axis), 0.3))[:, None]
        )
        q *= np.minimum(1, 0.985 / np.maximum(np.linalg.norm(q, axis=1), 1e-6))[:, None]
        q = p + (q - p) * inside[:, None]
        seen_at = 0.5 + q * np.array([1, -1.0]) * self.share / 2
        # the strands stand up from the bottom of the bowl: the tall ones shift against the low ones and throw a shadow
        axes = np.stack([self.side, -self.up], 1) * self.share / 2  # from space to the picture
        tall = texture(a.maps["orm"], seen_at)[:, 2]
        seen_at = seen_at - (ray @ axes) * ((tall - 0.4) * 0.050 * inside)[:, None]
        tall = texture(a.maps["orm"], seen_at)[:, 2]
        near = [
            texture(a.maps["orm"], seen_at + (light.key @ axes) * d)[:, 2] for d in (0.012, 0.028)
        ]
        lee = sat(np.maximum(near[0] - tall, (near[1] - tall) * 0.8) * 1.5) * inside
        colour = to_linear(texture(a.maps["colour"], seen_at))
        rel = (texture(a.maps["normal"], seen_at) * 2 - 1)[:, :2]
        orm = texture(a.maps["orm"], seen_at)
        relief = self.side * rel[:, :1] + self.up * rel[:, 1:2]
        away = self.side * q[:, :1] + self.up * q[:, 1:2]
        L = light.key
        wet = unit(n + relief * (1 - inside)[:, None])
        reach = np.array([0.42, 0.30, 0.26])
        white = sat((dot(wet, L)[:, None] + reach) / (1 + reach))
        bowl = unit(self.axis - away * 0.45 + relief * 1.3)
        into = sat(sat(n @ L) * 0.6 + self.axis @ L * 0.6) * 0.8 + 0.2
        gathered = sat(-(away @ L)) ** 2
        matt = (
            white
            + (
                (
                    into * (sat(bowl @ L) * 0.75 + 0.25) * 1.9 * (1 - 0.7 * lee)
                    + into * gathered * 2.2
                )[:, None]
                - white
            )
            * inside[:, None]
        )
        occ = orm[:, 0]
        tint = shade[:, None] ** np.array(
            [1.0, 1.18, 1.22]
        )  # light that comes past flesh is a little red
        fill = FLOOR + (SKY - FLOOR) * (n[:, 1:2] * 0.5 + 0.5)
        c = (
            colour
            * (
                KEY / np.pi * seen[:, None] * matt * (0.10 + 0.90 * tint)
                + fill * (2.4 + 1.8 * inside[:, None]) * tint
            )
            * occ[:, None]
        )
        rough = orm[:, 1] * (1 - inside) + 0.05 * inside
        c += shine(wet, v, L, np.maximum(rough, 0.09), 0.027) * KEY * (seen * shade)[:, None]
        nv = sat(dot(wet, v))
        c += (
            light.room(2 * dot(wet, v)[:, None] * wet - v, rough)
            * ((0.027 + 0.60 * (1 - nv) ** 5) * (0.15 + 0.85 * shade) ** 1.6)[:, None]
            * 2.4
        )
        c += (
            colour * (self.glow * (0.35 + 0.65 * inside) * occ)[:, None]
        )  # eyes that shine of themselves: the iris only, never the pupil
        return c


class Film:
    """The wet edge: flesh at the lid, clear water at the ball."""

    def __init__(self, flesh):
        self.flesh = to_linear(np.array(flesh, float) / 255)

    def film(self, under, n, uv, v, light, seen, shade):
        t = uv[:, 0]  # 0 at the lid, 1 at the ball
        L = light.key
        wrap = np.array([0.45, 0.22, 0.18])
        u = uv[:, 1:] * 2 * np.pi
        matt = self.flesh * (
            0.80
            + 0.13 * np.sin(u * 23 + 2 * np.sin(u * 5))
            + 0.10 * np.sin(u * 61 + 3 * np.sin(u * 9))
        )
        c = (
            matt
            * (
                KEY / np.pi * sat((dot(n, L)[:, None] + wrap) / (1 + wrap)) * seen[:, None]
                + (FLOOR + SKY) * 1.2 * shade[:, None]
            )
            * (0.35 + 0.65 * smooth(t, -0.1, 0.5))[:, None]
        )
        hold = (
            (1 - smooth(t + 0.10 * np.sin(u[:, 0] * 17 + 2 * np.sin(u[:, 0] * 7)), 0.10, 0.95))
            ** 1.3
            * 0.85
        )[:, None]
        c = under * (1 - hold) + c * hold
        nv = sat(dot(n, v))
        gloss = 1 - smooth(t, 0.93, 1.0)
        c += shine(n, v, L, np.full(len(n), 0.16), 0.03) * (KEY * seen * gloss)[:, None]
        return (
            c
            + light.room(2 * dot(n, v)[:, None] * n - v, np.full(len(n), 0.10))
            * ((0.03 + 0.7 * (1 - nv) ** 4) * gloss * (0.25 + 0.75 * shade))[:, None]
            * 1.5
        )


def ball(C, R, iris, bulge, S, look):
    """Rings from the pole; the cornea stands `bulge` out of the ball, softly up to 1.12 of the iris. The picture lies on it as `warp` says."""
    top = np.arcsin(min(iris / R, 0.95))
    th = np.r_[
        np.linspace(0, top * 0.86, 9),
        np.linspace(top * 0.92, top * 1.2, 9)[:],
        np.linspace(top * 1.2, np.radians(115), RINGS - 17)[1:],
    ]
    ph = np.arange(AROUND) * 2 * np.pi / AROUND

    def profile(t):
        lift = bulge * (
            0.5
            + 0.5
            * np.cos(np.pi * np.clip(np.sin(np.minimum(t, np.pi / 2)) * R / iris / 1.12, 0, 1))
        )
        return R * np.sin(t), R * np.cos(t) + lift

    rho, z = profile(th)
    e = 1e-4
    a, b = profile(th + e), profile(np.maximum(th - e, 0))
    nr, nz = -(a[1] - b[1]), a[0] - b[0]
    k = np.hypot(nr, nz)
    nr, nz = nr / k, nz / k
    nr[0], nz[0] = 0, 1
    out = np.cos(ph)[:, None] * look.side + np.sin(ph)[:, None] * look.up
    p = C + rho[:, None, None] * out[None] + (z[:, None] * look.axis)[:, None]
    n = nr[:, None, None] * out[None] + (nz[:, None] * look.axis)[:, None]
    seam = np.arcsin(min(LIMIT * iris / R, 0.98))
    s = np.where(th <= seam, rho / iris, warp(S, LIMIT + np.maximum(th - seam, 0) * R / iris))
    uv = 0.5 + np.stack([s[:, None] * np.cos(ph), -s[:, None] * np.sin(ph)], -1) * S["share"] / 2
    i, j = np.meshgrid(np.arange(len(th) - 1), np.arange(AROUND), indexing="ij")
    A, B, D, E = (
        i * AROUND + j,
        i * AROUND + (j + 1) % AROUND,
        (i + 1) * AROUND + j,
        (i + 1) * AROUND + (j + 1) % AROUND,
    )
    t = np.concatenate(
        [np.stack([A, D, E], -1).reshape(-1, 3), np.stack([A, E, B], -1).reshape(-1, 3)[AROUND:]]
    )
    return p.reshape(-1, 3), n.reshape(-1, 3), uv.reshape(-1, 2), t, np.repeat(th, AROUND)


def opening(head, C, R, look, near=0.42, count=180):
    """The angle from the look at which the lids begin, all the way round, and how high they stand over the ball there."""
    ph = np.arange(count) * 2 * np.pi / count
    th = np.radians(np.arange(4, 112, 0.4))
    out = np.cos(ph)[:, None] * look.side + np.sin(ph)[:, None] * look.up
    d = np.cos(th)[None, :, None] * look.axis + np.sin(th)[None, :, None] * out[:, None]
    z = (
        head.nearest((C + d * R * 0.93).reshape(-1, 3), d.reshape(-1, 3), far=R * (near + 0.07))[
            0
        ].reshape(count, -1)
        - R * 0.07
    )
    shut = z < R * near * 0.999
    hold = np.stack([np.roll(shut, -k, 1) for k in range(9)]).all(0)
    hold[:, -9:] = True
    first = hold.argmax(1)
    edge = th[first]
    med = np.median(np.stack([np.roll(edge, k) for k in range(-4, 5)]), 0)
    edge = np.where(np.abs(edge - med) > np.radians(7), med, edge)
    edge = gaussian_filter1d(edge, 1.6, mode="wrap")
    at = np.minimum(np.searchsorted(th, edge) + 3, len(th) - 1)
    high = np.clip(np.take_along_axis(z, at[:, None], 1)[:, 0], 0, R * 0.07)
    high = gaussian_filter1d(
        np.median(np.stack([np.roll(high, k) for k in range(-3, 4)]), 0), 2.0, mode="wrap"
    )
    return ph, edge, high


def shade_of(head, p, n, R, rays=220):
    """How much of the sky a point of the ball sees past the head."""
    k = np.arange(rays) + 0.5
    a, r = np.pi * (1 + 5**0.5) * k, np.sqrt(k / rays)
    t = unit(np.cross(n, np.where(np.abs(n[:, :1]) < 0.8, [[1.0, 0, 0]], [[0, 1.0, 0]])))
    b = np.cross(n, t)
    free = np.zeros(len(p))
    for x, y, z in zip(r * np.cos(a), r * np.sin(a), np.sqrt(1 - r * r), strict=False):
        free += ~head.blocked(p + n * R * 0.012, x * t + y * b + z * n, far=R * 9)
    return free / rays


class Flesh:
    """The knob of flesh at the inner corner: wet, uneven, its colour and its bumps from noise."""

    def __init__(self, colour, along, seed=3):
        rng = np.random.default_rng(seed)
        n = 256
        g = [gaussian_filter(rng.normal(size=(n, n)), k, mode="wrap") for k in (3, 8, 22)]
        self.noise = np.stack([q / q.std() for q in g], -1).astype(np.float32)
        dy, dx = np.gradient(self.noise @ np.array([0.7, 1.6, 1.5], np.float32))
        self.slope = np.stack([dx, -dy], -1).astype(np.float32)
        self.colour, self.along = to_linear(np.array(colour, float) / 255), along

    def film(self, under, n, uv, v, light, seen, shade):
        out = np.linalg.norm((uv - 0.5) / 0.24, axis=1)
        hold = 0.94 * (1 - smooth(out, 0.45, 1.0))[:, None]  # it melts into the white
        q = texture(self.noise, uv)
        d = texture(self.slope, uv)
        t = unit(self.along - n * (n @ self.along)[:, None])
        wet = unit(n + 0.55 * (t * d[:, :1] + np.cross(n, t) * d[:, 1:]))
        c = self.colour * np.clip(
            1 + 0.10 * q[:, :1] + 0.16 * q[:, 1:2] * [0.5, 1, 1] + 0.12 * q[:, 2:] * [0.4, 1, 1],
            0.4,
            1.7,
        )
        reach = np.array([0.50, 0.24, 0.20])
        fill = FLOOR + (SKY - FLOOR) * (n[:, 1:2] * 0.5 + 0.5)
        L = light.key
        c = (
            c
            * (
                KEY
                / np.pi
                * sat((dot(wet, L)[:, None] + reach) / (1 + reach))
                * (0.12 + 0.88 * seen[:, None])
                + fill * 2.4
            )
            * shade[:, None]
        )
        c += shine(wet, v, L, np.full(len(n), 0.20), 0.035) * KEY * (seen * shade)[:, None]
        nv = sat(dot(wet, v))
        c += (
            light.room(2 * dot(wet, v)[:, None] * wet - v, np.full(len(n), 0.14))
            * ((0.035 + 0.6 * (1 - nv) ** 5) * shade)[:, None]
            * 2.2
        )
        return under * (1 - hold) + c * hold


def knob(head, C, R, look, ph, edge, size, colour, seed=3):
    """The knob and the fold beside it, put into the inner corner that `opening` found. size: half length, half height, how far it stands out, all in radii of the ball."""
    inner = np.array(
        [-np.sign(C[0]), 0, 1.0]
    )  # towards the nose, for eyes ahead and for eyes at the side
    turn = 0.0 if look.side @ inner > 0 else np.pi
    off = np.mod(ph - turn + np.pi, 2 * np.pi) - np.pi
    k = np.argmax(np.where(np.abs(off) < 0.9, edge, 0))
    a, th = ph[k], edge[k] - size[0] * 0.30
    out = np.cos(a) * look.side + np.sin(a) * look.up
    mid = np.cos(th) * look.axis + np.sin(th) * out
    along, across = (
        np.cos(th) * out - np.sin(th) * look.axis,
        -np.sin(a) * look.side + np.cos(a) * look.up,
    )
    rng = np.random.default_rng(seed)
    n = 65
    v, u = np.meshgrid(np.linspace(-1, 1, n), np.linspace(-1, 1, n), indexing="ij")
    x, y = u * np.sqrt(1 - v * v / 2), v * np.sqrt(1 - u * u / 2)  # a square drawn into a disc
    high = np.zeros_like(x)
    for _ in range(9):  # some round lumps that melt together
        cx, cy, w = rng.uniform(-0.45, 0.45), rng.uniform(-0.40, 0.40), rng.uniform(0.35, 0.65)
        high += np.exp(-((x - cx) ** 2 + (y - cy) ** 2) / w**2 * 2.2) * rng.uniform(0.10, 0.30)
    fold = (
        0.16
        * np.exp(-(((x + 0.80 - 0.22 * y * y) / 0.20) ** 2))
        * np.sqrt(np.clip(1 - y * y, 0, 1))
    )
    r2 = x * x + y * y
    high = high * np.clip(1 - r2, 0, 1) ** 0.8 + fold - 0.10 * r2**3
    noise = gaussian_filter(rng.normal(size=(n, n)), 1.8)
    high = high + noise / noise.std() * 0.018 * (1 - r2)
    d = unit(mid + (x * size[0])[..., None] * along + (y * size[1])[..., None] * across)
    p = (C + d * (R * (1.0 + high * size[2]))[..., None]).reshape(-1, 3)
    i, j = np.meshgrid(np.arange(n - 1), np.arange(n - 1), indexing="ij")
    A = (i * n + j).reshape(-1)
    t = np.concatenate([np.stack([A, A + 1, A + n + 1], -1), np.stack([A, A + n + 1, A + n], -1)])
    nn = np.zeros_like(p)
    face = np.cross(p[t[:, 1]] - p[t[:, 0]], p[t[:, 2]] - p[t[:, 0]])
    for c in range(3):
        np.add.at(nn, t[:, c], face)
    nn = unit(nn)
    nn *= np.sign(dot(nn, d.reshape(-1, 3)))[:, None]
    uv = np.stack([u, v], -1).reshape(-1, 2) * 0.24 + 0.5
    shade = np.clip(shade_of(head, p, nn, R, 120) ** 0.8, 0.05, 1)
    return Part(p, nn, uv, t, None, eye=Flesh(colour, along, seed), shade=shade, clear=True)


def fit(points, normals, triangles, C, R, spec, maps, S, turned):
    """points and triangles of the head without its old ball. spec: yaw, pitch, bulge, edge (degrees), flesh, lash (how dark right under the lid)."""
    head = Rays(points, triangles, np.zeros(len(triangles), np.int64))
    axis = direction(spec["yaw"], spec["pitch"])
    iris = S["iris"] * R
    look = Look(axis, iris, S["share"], turned, spec.get("glow", 0.0))
    p, n, uv, t, th = ball(C, R, iris, spec.get("bulge", 0.17) * iris, S, look)
    ph, edge, high = opening(head, C, R, look)
    d = unit(p - C)
    here = np.mod(np.arctan2(d @ look.up, d @ look.side), 2 * np.pi)
    lid = np.interp(here, np.r_[ph, 2 * np.pi], np.r_[edge, edge[0]])
    height = np.sin(here) * (-1 if turned else 1)  # 1 under the upper lid, -1 over the lower one
    free = shade_of(head, p, n, R)
    reach = np.radians(6 + 9 * smooth(height, -0.2, 0.8))
    lash = spec.get("lash", 0.6) * (0.55 + 0.45 * smooth(height, -0.3, 0.5))
    shade = free**1.15 * (1 - lash * np.exp(-np.maximum(lid - th, 0) / reach))
    eye = Part(p, n, uv, t, maps, eye=look, shade=np.clip(shade, 0.02, 1))
    # the wet edge: from under the lid down to the ball
    m = len(ph)
    updown = np.sin(ph) * (-1 if turned else 1)
    wide = np.radians(spec.get("edge", 4.0) * (1 - 0.55 * smooth(updown, 0.1, 0.7)))
    out = np.cos(ph)[:, None] * look.side + np.sin(ph)[:, None] * look.up
    rows = np.linspace(0, 1, 9)
    Q = []
    for x in rows:
        a = edge + np.radians(1.4) * (1 - x) - wide * x
        stand = np.maximum(high, R * 0.012) * 0.92 * (1 - x) ** 2.2 + R * 0.0035
        s = np.sin(a) * R / iris
        stand = stand + spec.get("bulge", 0.17) * iris * (
            0.5 + 0.5 * np.cos(np.pi * np.clip(s / 1.12, 0, 1))
        )
        Q.append(C + (np.cos(a)[:, None] * axis + np.sin(a)[:, None] * out) * (R + stand)[:, None])
    Q = np.stack(Q)
    i, j = np.meshgrid(np.arange(len(rows) - 1), np.arange(m), indexing="ij")
    A, B, D, E = i * m + j, i * m + (j + 1) % m, (i + 1) * m + j, (i + 1) * m + (j + 1) % m
    ft = np.concatenate(
        [np.stack([A, B, E], -1).reshape(-1, 3), np.stack([A, E, D], -1).reshape(-1, 3)]
    )
    q = Q.reshape(-1, 3)
    fn = np.zeros_like(q)
    face = np.cross(q[ft[:, 1]] - q[ft[:, 0]], q[ft[:, 2]] - q[ft[:, 0]])
    for k in range(3):
        np.add.at(fn, ft[:, k], face)
    fn = unit(fn)
    fn *= np.sign(dot(fn, unit(q - C)))[:, None]
    gone = smooth(high, R * 0.045, R * 0.066)  # no lid near the ball, so no wet edge there
    low = np.maximum(np.repeat(rows, m), np.tile(gone, len(rows)))
    fuv = np.stack([low, np.tile(ph / (2 * np.pi), len(rows))], 1)
    film = Part(
        q,
        fn,
        fuv,
        ft,
        None,
        eye=Film(spec["flesh"]),
        shade=np.clip(shade_of(head, q, fn, R, 80) * 0.9 + 0.08, 0, 1),
        clear=True,
    )
    numbers = dict(
        ball_mm=round(R * 1000, 1),
        iris_mm=round(2 * iris * 1000, 1),
        opening_deg=[
            round(
                float(
                    np.degrees(edge[np.argmin(np.abs(np.mod(ph - w + np.pi, 2 * np.pi) - np.pi))])
                ),
                1,
            )
            for w in (0, np.pi / 2, np.pi, 3 * np.pi / 2)
        ],
        lid_gap_mm=[round(float(high.min()) * 1000, 2), round(float(high.max()) * 1000, 2)],
        triangles=[len(t), len(ft)],
    )
    more = [eye, film]
    if "knob" in spec:
        more.append(knob(head, C, R, look, ph, edge, spec["knob"], spec["flesh_knob"]))
    return more, numbers
