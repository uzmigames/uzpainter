# ruff: noqa: E501, E741
"""Pictures of a head on the processor (numpy + numba, 6 threads): a small ray caster with one key light, one soft window, a room of sky and floor.
Only what a game draws is used: maps, a soft shadow of the key light, a mirrored room. No ambient occlusion is computed here, so the shade that is
seen under a lid is the shade that the maps and the pieces bring. Space: glTF (+Y up, +Z ahead), metres."""

import json
import struct

import cv2
import numpy as np
from numba import njit, prange, set_num_threads

set_num_threads(6)
cv2.setNumThreads(6)


def unit(v):
    return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-12)


def dot(a, b):
    return (a * b).sum(-1)


def sat(x):
    return np.clip(x, 0, 1)


def smooth(x, a, b):
    return (lambda t: t * t * (3 - 2 * t))(np.clip((x - a) / (b - a), 0, 1))


def to_linear(c):
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def to_srgb(c):
    return np.where(c <= 0.0031308, c * 12.92, 1.055 * np.maximum(c, 1e-6) ** (1 / 2.4) - 0.055)


# ---------------------------------------------------------------- reading a GLB
KIND = {5120: "i1", 5121: "u1", 5122: "<i2", 5123: "<u2", 5125: "<u4", 5126: "<f4"}
WIDE = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


class Glb:
    def __init__(self, path):
        with open(path, "rb") as f:
            size = struct.unpack("<I", f.read(20)[12:16])[0]
            self.doc = json.loads(f.read(size))
            f.read(8)
            self.blob = f.read()

    def values(self, i):
        a = self.doc["accessors"][i]
        v = self.doc["bufferViews"][a["bufferView"]]
        t, w = np.dtype(KIND[a["componentType"]]), WIDE[a["type"]]
        at, step = (
            v.get("byteOffset", 0) + a.get("byteOffset", 0),
            v.get("byteStride", t.itemsize * w),
        )
        raw = np.frombuffer(self.blob, "u1", step * (a["count"] - 1) + t.itemsize * w, at)
        rows = np.lib.stride_tricks.as_strided(raw, (a["count"], t.itemsize * w), (step, 1))
        return np.ascontiguousarray(rows).view(t).reshape(a["count"], w)

    def image(self, texture):
        i = self.doc["images"][self.doc["textures"][texture["index"]]["source"]]
        v = self.doc["bufferViews"][i["bufferView"]]
        raw = np.frombuffer(self.blob, "u1", v["byteLength"], v.get("byteOffset", 0))
        return cv2.imdecode(raw, cv2.IMREAD_COLOR)[..., ::-1]

    def parts(self, names):
        """Every primitive whose material is in `names`: points, normals, uv, triangles, material."""
        for mesh in self.doc["meshes"]:
            for p in mesh["primitives"]:
                m = self.doc["materials"][p["material"]]
                a = p["attributes"]
                if m["name"] in names and "TEXCOORD_0" in a:
                    yield (
                        *(
                            self.values(a[k]).astype(float)
                            for k in ("POSITION", "NORMAL", "TEXCOORD_0")
                        ),
                        self.values(p["indices"]).reshape(-1, 3).astype(np.int64),
                        m,
                    )

    def maps(self, m):
        pbr = m.get("pbrMetallicRoughness", {})
        found = {
            "colour": pbr.get("baseColorTexture"),
            "orm": pbr.get("metallicRoughnessTexture"),
            "normal": m.get("normalTexture"),
            "glow": m.get("emissiveTexture"),
        }
        return {k: self.image(t) for k, t in found.items() if t}


# ---------------------------------------------------------------- rays
@njit(cache=False)
def _split(lo, hi, mid, order, box_lo, box_hi, kids):
    stack = [(0, 0, len(order))]
    used = 1
    while stack:
        n, a, b = stack.pop()
        for k in range(3):
            box_lo[n, k] = 1e30
            box_hi[n, k] = -1e30
        cl = np.full(3, 1e30)
        ch = np.full(3, -1e30)
        for i in range(a, b):
            for k in range(3):
                t = order[i]
                box_lo[n, k] = min(box_lo[n, k], lo[t, k])
                box_hi[n, k] = max(box_hi[n, k], hi[t, k])
                cl[k] = min(cl[k], mid[t, k])
                ch[k] = max(ch[k], mid[t, k])
        if b - a <= 4:
            kids[n, 0] = a
            kids[n, 1] = -b
            continue
        axis = int(np.argmax(ch - cl))
        part = order[a:b]
        order[a:b] = part[np.argsort(mid[part, axis])]
        c = (a + b) // 2
        kids[n, 0] = used
        kids[n, 1] = used + 1
        stack.append((used, a, c))
        stack.append((used + 1, c, b))
        used += 2
    return used


@njit(cache=False)
def _cast(o, d, far, first, T, lo, hi, kids, who, skip):
    """The nearest triangle on a ray (or any, if first); triangles of the part `skip` let it through."""
    best, hit, bu, bv = far, -1, 0.0, 0.0
    ix, iy, iz = (
        1 / (d[0] if abs(d[0]) > 1e-12 else 1e-12),
        1 / (d[1] if abs(d[1]) > 1e-12 else 1e-12),
        1 / (d[2] if abs(d[2]) > 1e-12 else 1e-12),
    )
    stack = np.empty(64, np.int64)
    stack[0] = 0
    top = 1
    while top:
        top -= 1
        n = stack[top]
        a, b = (lo[n, 0] - o[0]) * ix, (hi[n, 0] - o[0]) * ix
        near, away = min(a, b), max(a, b)
        a, b = (lo[n, 1] - o[1]) * iy, (hi[n, 1] - o[1]) * iy
        near, away = max(near, min(a, b)), min(away, max(a, b))
        a, b = (lo[n, 2] - o[2]) * iz, (hi[n, 2] - o[2]) * iz
        near, away = max(near, min(a, b)), min(away, max(a, b))
        if away < max(near, 0) or near > best:
            continue
        if kids[n, 1] > 0:
            stack[top] = kids[n, 0]
            stack[top + 1] = kids[n, 1]
            top += 2
            continue
        for t in range(kids[n, 0], -kids[n, 1]):
            if who[t] in skip:
                continue
            p, e, g = T[t, 0], T[t, 1], T[t, 2]
            h0, h1, h2 = (
                d[1] * g[2] - d[2] * g[1],
                d[2] * g[0] - d[0] * g[2],
                d[0] * g[1] - d[1] * g[0],
            )
            det = e[0] * h0 + e[1] * h1 + e[2] * h2
            if abs(det) < 1e-18:
                continue
            s0, s1, s2 = o[0] - p[0], o[1] - p[1], o[2] - p[2]
            u = (s0 * h0 + s1 * h1 + s2 * h2) / det
            if u < 0 or u > 1:
                continue
            q0, q1, q2 = s1 * e[2] - s2 * e[1], s2 * e[0] - s0 * e[2], s0 * e[1] - s1 * e[0]
            v = (d[0] * q0 + d[1] * q1 + d[2] * q2) / det
            if v < 0 or u + v > 1:
                continue
            z = (g[0] * q0 + g[1] * q1 + g[2] * q2) / det
            if 1e-7 < z < best:
                best, hit, bu, bv = z, t, u, v
                if first:
                    return best, hit, bu, bv
    return best, hit, bu, bv


@njit(parallel=True, cache=False)
def _cast_all(o, d, far, first, T, lo, hi, kids, who, skip):
    z, f, u, v = np.empty(len(o)), np.empty(len(o), np.int64), np.empty(len(o)), np.empty(len(o))
    for i in prange(len(o)):
        z[i], f[i], u[i], v[i] = _cast(o[i], d[i], far, first, T, lo, hi, kids, who, skip)
    return z, f, u, v


class Rays:
    """Triangles in a tree. points n x 3, triangles m x 3, who: the number of the part of each triangle."""

    def __init__(self, points, triangles, who):
        T = points[triangles]
        order = np.arange(len(T))
        lo, hi, kids = (
            np.zeros((2 * len(T) + 8, 3)),
            np.zeros((2 * len(T) + 8, 3)),
            np.zeros((2 * len(T) + 8, 2), np.int64),
        )
        n = _split(T.min(1), T.max(1), T.mean(1), order, lo, hi, kids)
        self.order = order
        E = np.stack([T[:, 0], T[:, 1] - T[:, 0], T[:, 2] - T[:, 0]], 1)[order]
        self.data = E, lo[:n], hi[:n], kids[:n], who[order]

    def nearest(self, o, d, far=1e9, skip=(-1,)):
        z, f, u, v = _cast_all(o, d, far, False, *self.data, np.array(skip))
        return z, np.where(f >= 0, self.order[f], -1), u, v

    def blocked(self, o, d, far=1e9, skip=(-1,)):
        return _cast_all(o, d, far, True, *self.data, np.array(skip))[1] >= 0


# ---------------------------------------------------------------- light
KEY = 3.1  # the key light on a white matt surface that faces it, times pi
SKY, FLOOR = np.array([0.115, 0.125, 0.140]), np.array([0.060, 0.050, 0.043])


class Light:
    """The key light and the room hang on the camera, so that every picture of every head has the same light."""

    def __init__(self, right, up, view, key=(-0.55, 0.62, 0.62)):
        self.axes = right, up, view
        self.key = unit(key[0] * right + key[1] * up + key[2] * view)

    def room(self, r, rough):
        """What is mirrored: floor and sky with a soft line between them, a tall window up on the left, a weak wide one on the right."""
        x, y, z = (dot(r, a) for a in self.axes)
        soft = 0.05 + rough * 0.9
        c = FLOOR + (SKY - FLOOR) * smooth(r[:, 1], -0.12 - soft, 0.12 + soft)[:, None]

        def window(cx, cy, w, h, power):
            s = 0.025 + rough * 0.8

            def inside(d, half):
                return smooth(half + s - np.abs(d), 0, 2 * s)

            return (
                power
                * inside(x - cx, w)
                * inside(y - cy, h)
                * (z > 0)
                * (w * h / ((w + rough * 0.6) * (h + rough * 0.6)))
            )

        light = window(-0.42, 0.46, 0.13, 0.20, 5.0) + window(0.62, 0.20, 0.10, 0.34, 0.55)
        return c + light[:, None] * np.array([1.0, 0.97, 0.93])


def texture(im, uv):
    """uv from the upper left corner, as in glTF."""
    h, w = im.shape[:2]
    x, y = (
        ((uv[:, 0] % 1) * w - 0.5).astype(np.float32),
        ((uv[:, 1] % 1) * h - 0.5).astype(np.float32),
    )
    rows = 30000
    parts = [
        cv2.remap(
            im,
            x[i : i + rows, None],
            y[i : i + rows, None],
            cv2.INTER_LINEAR,
            borderMode=cv2.BORDER_WRAP,
        ).reshape(-1, *im.shape[2:])
        for i in range(0, len(x), rows)
    ]
    return np.concatenate(parts).astype(float) / (255.0 if im.dtype == np.uint8 else 1.0)


def shine(n, v, l, rough, f0):
    h = unit(l + v)
    nl, nv, nh, vh = sat(dot(n, l)), sat(dot(n, v)) + 1e-4, sat(dot(n, h)), sat(dot(v, h))
    a = np.maximum(rough, 0.04) ** 4
    d = a / (np.pi * (nh * nh * (a - 1) + 1) ** 2)
    g = 0.5 / np.maximum(
        nl * np.sqrt(a + (1 - a) * nv * nv) + nv * np.sqrt(a + (1 - a) * nl * nl), 1e-6
    )
    return (d * g * nl)[:, None] * (f0 + (1 - f0) * ((1 - vh) ** 5)[:, None])


class Part:
    """p, n, uv, t and maps (colour, orm, normal, glow) or, with `eye`, the numbers of an eye (see eye_pieces.py)."""

    def __init__(self, p, n, uv, t, maps, eye=None, shade=None, clear=False):
        self.p, self.n, self.uv, self.t, self.maps, self.eye, self.shade, self.clear = (
            p,
            n,
            uv,
            t,
            maps,
            eye,
            shade,
            clear,
        )


class Scene:
    def __init__(self, parts, bias=2e-4):
        """bias: how far off the surface a shadow ray starts, metres (the low mesh has corners that would shade themselves)."""
        self.parts, self.bias = parts, bias
        first, off = [], 0
        for a in parts:
            first.append(off)
            off += len(a.p)
        self.p = np.concatenate([a.p for a in parts])
        self.n = np.concatenate([a.n for a in parts])
        self.uv = np.concatenate([a.uv for a in parts])
        self.t = np.concatenate([a.t + o for a, o in zip(parts, first, strict=False)])
        self.shade = np.concatenate(
            [np.ones(len(a.p)) if a.shade is None else a.shade for a in parts]
        )
        self.who = np.concatenate([np.full(len(a.t), i) for i, a in enumerate(parts)])
        self.rays = Rays(self.p, self.t, self.who)
        T, U = self.p[self.t], self.uv[self.t]
        e, g, a, b = T[:, 1] - T[:, 0], T[:, 2] - T[:, 0], U[:, 1] - U[:, 0], U[:, 2] - U[:, 0]
        self.tangent = unit(
            (e * b[:, 1:] - g * a[:, 1:]) * np.sign(a[:, 0] * b[:, 1] - a[:, 1] * b[:, 0])[:, None]
        )
        self.other = np.where((a[:, 0] * b[:, 1] - a[:, 1] * b[:, 0]) > 0, -1.0, 1.0)

    def draw(self, at, yaw, pitch, tall, size, grid=3, seed=1, key=(-0.55, 0.62, 0.62)):
        """A picture `size` (w, h) of `tall` metres round the point `at`, seen from yaw (degrees, 0 = from ahead, + = toward the creature's left) and pitch."""
        w, h = size
        y, p = np.radians([yaw, pitch])
        view = np.array([np.sin(y) * np.cos(p), np.sin(p), np.cos(y) * np.cos(p)])
        right = unit(np.cross([0, 1.0, 0], view))
        up = np.cross(view, right)
        rng = np.random.default_rng(seed)
        total = np.zeros((h * w, 3))
        light = Light(right, up, view, key)
        away = tall * 9  # a long lens
        for gy in range(grid):
            for gx in range(grid):
                jx, jy = (rng.random((2, h * w)) + np.array([[gx], [gy]])) / grid
                x = (np.tile(np.arange(w), h) + jx - w / 2) / h * tall
                z = -(np.repeat(np.arange(h), w) + jy - h / 2) / h * tall
                o = np.tile(np.asarray(at, float) + view * away, (h * w, 1))
                d = unit(x[:, None] * right + z[:, None] * up - view * away)
                total += np.minimum(self.colour(o, d, light, rng), 4.0)
        c = total / grid**2
        c = c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14)  # film curve
        return (
            (to_srgb(np.clip(c, 0, 1)).reshape(h, w, 3) * 255 + rng.random((h, w, 1)))
            .clip(0, 255)
            .astype(np.uint8)
        )

    def colour(self, o, d, light, rng):
        out = np.tile(np.array([0.018, 0.019, 0.021]), (len(o), 1))
        clear = [i for i, a in enumerate(self.parts) if a.clear]
        z, f, u, v = self.rays.nearest(o, d, skip=clear or (-1,))
        on = f >= 0
        o2, d2, f, u, v, z = o[on], d[on], f[on], u[on], v[on], z[on]
        P, W, tri, who = (
            o2 + d2 * z[:, None],
            np.stack([1 - u - v, u, v], 1),
            self.t[f],
            self.who[f],
        )
        n, uv, shade = (
            unit((self.n[tri] * W[..., None]).sum(1)),
            (self.uv[tri] * W[..., None]).sum(1),
            (self.shade[tri] * W).sum(1),
        )
        T = self.p[self.t[f]]
        unit(np.cross(T[:, 1] - T[:, 0], T[:, 2] - T[:, 0]))
        seen = np.zeros(len(P))
        for _ in range(2):
            l = unit(light.key + rng.normal(0, 0.045, (len(P), 3)))
            start = P + n * self.bias
            seen += ~self.rays.blocked(start, l, skip=clear or (-1,)) / 2
        c = np.zeros((len(P), 3))
        for i, a in enumerate(self.parts):
            k = np.flatnonzero(who == i)
            if len(k):
                how = a.eye.lit if a.eye else self.skin
                c[k] = how(
                    a,
                    P[k],
                    n[k],
                    uv[k],
                    self.tangent[f[k]],
                    self.other[f[k]],
                    -d2[k],
                    light,
                    seen[k],
                    shade[k],
                )
        for i in clear:  # a clear film: only its shine and a little of its own colour
            a = self.parts[i]
            z1, f1, u1, v1 = self.rays.nearest(
                o2, d2, far=1e9, skip=[j for j in range(len(self.parts)) if j != i]
            )
            k = np.flatnonzero((f1 >= 0) & (z1 < z))
            if len(k):
                W = np.stack([1 - u1 - v1, u1, v1], 1)[k]
                q = self.t[f1[k]]
                n1, uv1, s1 = (
                    unit((self.n[q] * W[..., None]).sum(1)),
                    (self.uv[q] * W[..., None]).sum(1),
                    (self.shade[q] * W).sum(1),
                )
                c[k] = a.eye.film(c[k], n1, uv1, -d2[k], light, seen[k], s1)
        out[on] = c
        return out

    def skin(self, a, P, n, uv, tangent, other, v, light, seen, shade):
        m = a.maps
        colour = to_linear(texture(m["colour"], uv))
        occ, rough, metal = (
            texture(m["orm"], uv).T
            if "orm" in m
            else (np.ones(len(P)), np.full(len(P), 0.5), np.zeros(len(P)))
        )
        if "normal" in m:
            q = texture(m["normal"], uv) * 2 - 1
            t = unit(tangent - n * dot(tangent, n)[:, None])
            n = unit(
                t * q[:, :1] + np.cross(n, t) * (-other[:, None]) * q[:, 1:2] * -1 + n * q[:, 2:]
            )
        occ = occ * shade
        f0 = 0.04 + (colour - 0.04) * metal[:, None]
        base = colour * (1 - metal[:, None])
        wrap = np.array([0.22, 0.10, 0.07])
        lamp = sat((dot(n, light.key)[:, None] + wrap) / (1 + wrap))
        fill = FLOOR + (SKY - FLOOR) * (n[:, 1:2] * 0.5 + 0.5)
        c = base * (KEY / np.pi * lamp * seen[:, None] + fill * 2.4 * occ[:, None])
        c += shine(n, v, light.key, rough, f0) * KEY * seen[:, None] * 0.8
        nv = sat(dot(n, v))
        f = f0 + (np.maximum(1 - rough, 0.04)[:, None] - f0) * ((1 - nv) ** 5)[:, None]
        r = 2 * dot(n, v)[:, None] * n - v
        c += light.room(r, rough) * f * (occ * (1 - rough * 0.4))[:, None]
        if "glow" in m:
            c += to_linear(texture(m["glow"], uv)) * 1.5
        return c
