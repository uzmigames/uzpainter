"""Alphas and masks on the surface of a mesh, per texel of its UV sheet, in millimetres.

`Sheet` holds, for every covered texel, its place, normal and the two directions of the UV on the
skin. Nothing here reads the UV as a distance, so no seam cuts a mark."""

import json
import struct
from pathlib import Path
from typing import Any

import cv2
import numpy as np

Array = Any  # numpy arrays of any shape: the shapes stand in the comments
KIND = {5126: "<f4", 5125: "<u4", 5123: "<u2", 5121: "u1"}


def glb(path: Path, name: str) -> tuple[Array, Array, Array, Array]:
    """Points, normals, UV (v up) in metres and the triangles of one mesh of a GLB."""
    raw = path.read_bytes()
    size = struct.unpack("<I", raw[12:16])[0]
    head = json.loads(raw[20 : 20 + size])
    blob = raw[28 + size :]

    def read(i: int) -> Array:
        a = head["accessors"][i]
        v = head["bufferViews"][a["bufferView"]]
        wide = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}[a["type"]]
        at = v.get("byteOffset", 0) + a.get("byteOffset", 0)
        got = np.frombuffer(blob, KIND[a["componentType"]], a["count"] * wide, at)
        return got.reshape(-1, wide)

    part = next(m for m in head["meshes"] if m["name"] == name)["primitives"][0]
    a = part["attributes"]
    uv = read(a["TEXCOORD_0"]) * [1, -1] + [0, 1]
    tri = read(part["indices"]).reshape(-1, 3).astype(np.int64)
    return read(a["POSITION"]).astype(float), read(a["NORMAL"]).astype(float), uv, tri


def fragments(corners: Array, wide: int, high: int) -> Any:
    """Pixels whose middle lies in a triangle (n, 3, 2 in pixels): (triangle, y, x, weights)."""
    low = np.clip(np.floor(corners.min(1) - 0.5), 0, [wide, high]).astype(int)
    top = np.clip(np.ceil(corners.max(1) + 0.5), 0, [wide, high]).astype(int)
    box = np.maximum(top - low, 0)
    count = box.prod(1)
    order = np.flatnonzero(count)
    a, b, c = (corners[:, i] for i in range(3))
    det = (b[:, 1] - c[:, 1]) * (a[:, 0] - c[:, 0]) + (c[:, 0] - b[:, 0]) * (a[:, 1] - c[:, 1])
    order = order[np.abs(det[order]) > 1e-9]
    ends = np.cumsum(count[order])
    for group in np.split(order, np.searchsorted(ends, np.arange(6e6, ends[-1], 6e6))):
        if not len(group):
            continue
        t = np.repeat(group, count[group])
        k = np.arange(len(t)) - np.repeat(np.cumsum(count[group]) - count[group], count[group])
        x = low[t, 0] + k % box[t, 0]
        y = low[t, 1] + k // box[t, 0]
        dx, dy = x + 0.5 - c[t, 0], y + 0.5 - c[t, 1]
        u = ((b[t, 1] - c[t, 1]) * dx + (c[t, 0] - b[t, 0]) * dy) / det[t]
        v = ((c[t, 1] - a[t, 1]) * dx + (a[t, 0] - c[t, 0]) * dy) / det[t]
        in_ = (u >= -1e-4) & (v >= -1e-4) & (u + v <= 1.0001)
        w = np.stack([u, v, 1 - u - v], 1)[in_].astype(np.float32)
        yield t[in_], y[in_], x[in_], w


def unit(a: Array) -> Array:
    return a / np.maximum(np.linalg.norm(a, axis=-1, keepdims=True), 1e-12)


class Sheet:
    """The covered texels of one UV sheet. Lengths in mm, `at` and `normal` (n, 3)."""

    def __init__(self, points: Array, normals: Array, uv: Array, tri: Array, size: int) -> None:
        self.points, self.normals, self.uv, self.tri, self.size = points, normals, uv, tri, size
        self.which = np.full((size, size), -1, np.int32)
        weight = np.zeros((size, size, 3), np.float32)
        flat = uv[tri] * [1, -1] * size + [0, size]
        for t, y, x, w in fragments(flat, size, size):
            self.which[y, x], weight[y, x] = t, w
        self.on = self.which >= 0
        self.y, self.x = np.nonzero(self.on)
        self.t, self.w = self.which[self.on], weight[self.on]
        self.at = self.lerp(points)
        self.normal = unit(self.lerp(normals))
        # the step on the skin, in mm, of one texel to the right and one down
        e = (points[tri[:, 1:]] - points[tri[:, :1]]).transpose(0, 2, 1)
        d = (flat[:, 1:] - flat[:, :1]).transpose(0, 2, 1)
        det = np.linalg.det(d)
        d[np.abs(det) < 1e-9] = np.eye(2) * 1e6
        self.step = np.einsum("nij,njk->nik", e, np.linalg.inv(d)).astype(np.float32)[self.t]
        self.number = np.full((size, size), -1, np.int32)
        self.number[self.on] = np.arange(len(self.t))
        off = cv2.distanceTransformWithLabels(
            (~self.on).astype(np.uint8), cv2.DIST_L2, 5, labelType=cv2.DIST_LABEL_PIXEL
        )[1]
        self.fill = self.number[self.on][np.argsort(off[self.on])][off - 1]

    def lerp(self, value: Array) -> Array:
        """A value of the points of the mesh, read at every texel."""
        got = value[self.tri[self.t]].astype(np.float32)
        return np.einsum("nij,ni->nj", got, self.w)

    def picture(self, value: Array) -> Array:
        """A value per texel as a picture; the empty ground takes the nearest texel (no seams)."""
        return value[self.fill]

    def blur(self, value: Array, mm: float) -> Array:
        """Smooth by a bell of `mm` over the sheet, only inside the islands."""
        scale = np.median(np.linalg.norm(self.step[::97, :, 0], axis=1))
        a = np.zeros((self.size, self.size, *value.shape[1:]), np.float32)
        a[self.on] = value
        s = max(float(mm / scale), 0.3)
        over = cv2.GaussianBlur(self.on.astype(np.float32), (0, 0), s)[self.on]
        got = cv2.GaussianBlur(a, (0, 0), s)[self.on]
        return got / (over if value.ndim == 1 else over[:, None])
