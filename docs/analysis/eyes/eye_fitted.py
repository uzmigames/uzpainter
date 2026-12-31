# ruff: noqa: E501
"""The eyes that `eye.fit` of UzToolbox put into the Glutton, drawn from the files it wrote, beside today's. Assets3D is only read.
    python docs/analysis/eyes/eye_fitted.py measure                    every level: triangles, and where the ball stands through a lid, old and new
    python docs/analysis/eyes/eye_fitted.py draw <level> [height] [views]   writes tmp/scratch/eyefit_<level>_<view>.png, today above and new below
    python docs/analysis/eyes/eye_fitted.py sheet                      writes glutton-fitted.jpg from the pictures of level 0
numba: PYTHONPATH=<Assets3D>/Tools/uv-relax-lib; PYTHONDONTWRITEBYTECODE=1."""

import json
import struct
import sys
import zlib
from itertools import product

import cv2
import numpy as np
from eye_draw import Glb, Part, Rays, Scene, dot, unit
from eye_pieces import Film, Flesh, Look, opening
from eye_show import HEADS, split

A = "G:/UzmiGames/Assets3D/"
SOURCE = A + "Creatures/Demons/Abyssal Glutton/Final/SKM_AbyssalGlutton"
FITTED = A + "Toolbox/out/merge/glutton-eyes/SKM_AbyssalGlutton_EyeTest"
SCRATCH = "tmp/scratch/eyefit_"
LEVELS = ("", "_LOD1", "_LOD2", "_LOD3")
SHARE, IRIS = 0.52, 0.37
FLESH, KNOB = (158, 60, 52), (190, 88, 78)


# ---------------------------------------------------------------- reading an FBX (binary), only what a picture needs
def nodes(data, at, end, wide):
    """name, values, children of every node of one list."""
    head = "<QQQB" if wide else "<IIIB"
    size = struct.calcsize(head)
    out = []
    while at + size <= end:
        stop, count, _, letters = struct.unpack_from(head, data, at)
        if stop == 0:
            break
        at += size
        name = data[at : at + letters].decode()
        at += letters
        values = []
        for _ in range(count):
            kind = chr(data[at])
            at += 1
            if kind in "YCIFDL":
                form = {"Y": "<h", "C": "<B", "I": "<i", "F": "<f", "D": "<d", "L": "<q"}[kind]
                values.append(struct.unpack_from(form, data, at)[0])
                at += struct.calcsize(form)
            elif kind in "SR":
                n = struct.unpack_from("<I", data, at)[0]
                values.append(data[at + 4 : at + 4 + n])
                at += 4 + n
            else:
                n, packed, length = struct.unpack_from("<III", data, at)
                raw = data[at + 12 : at + 12 + length]
                form = {"d": "<f8", "f": "<f4", "i": "<i4", "l": "<i8", "b": "u1"}[kind]
                values.append(np.frombuffer(zlib.decompress(raw) if packed else raw, form, n))
                at += 12 + length
        out.append((name, values, nodes(data, at, stop, wide)))
        at = stop
    return out


def child(node, name):
    return next((n for n in node[2] if n[0] == name), None)


def turn(model):
    """The rotation of a Model node: these files hold their points Z-up and stand them up with it, though GlobalSettings says Y-up."""
    found = np.eye(3)
    for p in child(model, "Properties70")[2]:
        if p[1][0] == b"Lcl Rotation":
            for k, angle in enumerate(np.radians(p[1][-3:])):
                a, b, m = (k + 1) % 3, (k + 2) % 3, np.eye(3)
                m[a, a] = m[b, b] = np.cos(angle)
                m[a, b], m[b, a] = -np.sin(angle), np.sin(angle)
                found = m @ found
    return found


def layer(mesh, kind, values, index, width, corners, polygon_of):
    """The first layer of a kind, one row per corner."""
    n = child(mesh, kind)
    if n is None:
        return None
    v = child(n, values)[1][0].reshape(-1, width)
    how = child(n, "MappingInformationType")[1][0]
    i = {b"ByPolygonVertex": np.arange(len(corners)), b"ByPolygon": polygon_of}.get(how, corners)
    if index and child(n, "ReferenceInformationType")[1][0] == b"IndexToDirect":
        i = child(n, index)[1][0][i]
    return v[i]


def read_fbx(path):
    """Corners as points of their own, in glTF axes and metres: points, normals, uv (V down), triangles, shade, material name of each triangle."""
    with open(path, "rb") as f:
        data = f.read()
    tree = nodes(data, 27, len(data), struct.unpack_from("<I", data, 23)[0] >= 7500)
    top = {n[0]: n for n in tree}
    axis = {p[1][0]: p[1][-1] for p in child(top["GlobalSettings"], "Properties70")[2]}
    objects = {n[1][0]: n for n in top["Objects"][2] if n[1]}
    links = [(c[1][1], c[1][2]) for c in top["Connections"][2] if c[1][0] == b"OO"]
    found = []
    for a, b in links:
        g = objects.get(a)
        if g is None or g[0] != "Geometry" or b not in objects or objects[b][0] != "Model":
            continue
        slots = [
            objects[c][1][1].split(b"\0")[0].decode()
            for c, d in links
            if d == b and c in objects and objects[c][0] == "Material"
        ]
        raw = child(g, "PolygonVertexIndex")[1][0]
        corners = np.where(raw < 0, ~raw, raw)
        ends = np.flatnonzero(raw < 0) + 1
        starts = np.r_[0, ends[:-1]]
        polygon = np.repeat(np.arange(len(ends)), ends - starts)
        p = child(g, "Vertices")[1][0].reshape(-1, 3)[corners] * axis[b"UnitScaleFactor"] / 100
        n = layer(g, "LayerElementNormal", "Normals", "NormalsIndex", 3, corners, polygon)
        p, n = (q @ turn(objects[b]).T for q in (p, n))
        uv = layer(g, "LayerElementUV", "UV", "UVIndex", 2, corners, polygon) * [1, -1] + [0, 1]
        shade = layer(g, "LayerElementColor", "Colors", "ColorIndex", 4, corners, polygon)[:, 0]
        m = child(child(g, "LayerElementMaterial"), "Materials")[1][0]
        m = m if len(m) == len(ends) else np.full(len(ends), m[0])
        t, of = [], []
        for k in range(2, (ends - starts).max()):  # fans
            has = np.flatnonzero(ends - starts > k)
            t.append(np.stack([starts[has], starts[has] + k - 1, starts[has] + k], 1))
            of.append(m[has])
        found.append(
            (p, unit(n), uv, np.concatenate(t), shade, np.array(slots)[np.concatenate(of)])
        )
    return found


# ---------------------------------------------------------------- the two heads of a level
def balls():
    """Middle, radius, look and half turn of both balls as eye.fit used them, in glTF axes."""
    with open(FITTED.rsplit("/", 1)[0] + "/report.json", encoding="utf-8") as f:
        eyes = json.load(f)["eyes"]
    return [
        (
            *(np.array(e[k])[[0, 2, 1]] * [1, 1, -1] for k in ("middle", "look")),
            e["radius"],
            e["half_turn"],
        )
        for e in eyes
    ]


def today(level):
    g = Glb(SOURCE + LEVELS[level] + ".glb")
    return [(p, n, uv, t, g.maps(m)) for p, n, uv, t, m in g.parts(["Body"])]


def fitted(level):
    """The new file cut by material: name, points, normals, uv, triangles, shade."""
    out = []
    for p, n, uv, t, shade, name in read_fbx(FITTED + LEVELS[level] + ".fbx"):
        for k in np.unique(name):
            c = t[name == k]
            who, c = np.unique(c, return_inverse=True)
            out.append((str(k), p[who], n[who], uv[who], c.reshape(-1, 3), shade[who]))
    return out


def scenes(level):
    old = today(level)
    maps = {
        k: cv2.imread(f"{FITTED.rsplit('/', 1)[0]}/Eye_Glutton_{role}.png")[..., ::-1].copy()
        for k, role in {"colour": "BaseColor", "normal": "Normal", "orm": "ORM"}.items()
    }
    eyes, new = balls(), []
    for name, p, n, uv, t, shade in fitted(level):
        if name == "Body":
            new.append(Part(p, n, uv, t, old[0][4]))
            continue
        mid = p[t].mean(1)
        near = np.argmin([np.linalg.norm(mid - e[0], axis=1) for e in eyes], 0)
        for i, (_, look, R, turned) in enumerate(eyes):
            c = t[near == i]
            if name == "Eye_Glutton":
                new.append(
                    Part(p, n, uv, c, maps, eye=Look(look, IRIS * R, SHARE, turned), shade=shade)
                )
            elif name == "Eye_Glutton_Edge":
                new.append(Part(p, n, uv, c, None, eye=Film(FLESH), shade=shade, clear=True))
            else:
                k = np.unique(c)
                along, across = np.linalg.lstsq(
                    np.c_[uv[k] - 0.5, np.ones(len(k))], p[k], rcond=None
                )[0][:2]
                w = uv
                if np.cross(n[k].mean(0), along) @ across < 0:  # V as in the prototype
                    w = uv * [1, -1] + [0, 1]
                new.append(
                    Part(p, n, w, c, None, eye=Flesh(KNOB, unit(along)), shade=shade, clear=True)
                )
    return Scene([Part(*a) for a in old], 1.2e-3), Scene(new, 1.2e-3)


def measure():
    """Rays from the middle of the ball, 180 round the look, 2 to 24 degrees beside the opening: the ball has to lie under the lid."""
    eyes = balls()
    for level in range(4):
        parts = fitted(level)
        p, _, _, t, _ = today(level)[0]
        old = split(p, t, [e[0] for e in eyes], eyes[0][2])
        name, q, n, _, c, _ = next(a for a in parts if a[0] == "Body")
        print(
            "level", level, "| triangles", len(t), "->", sum(len(a[4]) for a in parts),
            "| body without the old balls", (~old).sum(), "->", len(c),
            "| boxes differ by mm", round(1000 * max(np.abs(p.min(0) - q.min(0)).max(), np.abs(p.max(0) - q.max(0)).max()), 4),
        )  # fmt: skip
        for name, a, n, _, f, _ in parts:
            face = unit(np.cross(a[f[:, 1]] - a[f[:, 0]], a[f[:, 2]] - a[f[:, 0]]))
            words = [
                name,
                "normals with the winding",
                round(float((dot(face, n[f].mean(1)) > 0).mean()), 4),
            ]
            if name != "Body":
                mid = a[f].mean(1)
                middle = np.array([e[0] for e in eyes])
                m = middle[np.linalg.norm(mid[:, None] - middle, axis=2).argmin(1)]
                words += [
                    "looking away from the middle",
                    round(float((dot(n[f].mean(1), mid - m) > 0).mean()), 4),
                ]
            print("   ", *words)
        head = Rays(q, c, np.zeros(len(c), np.int64))
        _, b, _, _, f, _ = next(a for a in parts if a[0] == "Eye_Glutton")
        both = {
            "old": Rays(p, t[old], np.zeros(old.sum(), np.int64)),
            "new": Rays(b, f, np.zeros(len(f), np.int64)),
        }
        for i, (C, axis, R, turned) in enumerate(eyes):
            look = Look(axis, IRIS * R, SHARE, turned)
            ph, edge, _ = opening(head, C, R, look)
            d = np.array([
                np.cos(e + b) * axis + np.sin(e + b) * (np.cos(a) * look.side + np.sin(a) * look.up)
                for (a, e), b in product(zip(ph, edge, strict=True), np.radians(np.arange(2, 25, 2)))
            ])  # fmt: skip
            o = np.tile(C, (len(d), 1))
            for which, ball in both.items():
                high = ball.nearest(o, d, far=R * 1.5)[0]
                on = high < R * 1.49
                above = head.nearest(o + d * high[:, None], d, far=R * 0.42)[0] < R * 0.4199
                lid = head.nearest(o + d * R * 0.8, d, far=R * 0.42)[0] + R * 0.8
                poke = np.where(on & ~above & (lid < high), high - lid, 0) * 1000
                k = poke.reshape(180, 12)
                print(
                    "   ", ["right", "left"][i], which, "ball through the lid:", (poke > 0).sum(), "of", on.sum(),
                    "| deepest mm", round(float(poke.max()), 3),
                    "| more than 0.1 mm:", (poke > 0.1).sum(),
                    "| of them within 4 degrees of the opening:", (k[:, :2] > 0.1).sum(),
                )  # fmt: skip


def draw(level, h=300, views=("near", "side", "face")):
    H, w = HEADS["glutton"], h * 4 // 3
    c = np.array(H["balls"][0])
    at = {"near": (c, 0, 0, H["near"]), "side": (c, *H["side"], H["near"]), "face": H["face"]}
    both = scenes(level)
    for v in views:
        im = np.vstack([s.draw(*at[v], (w, h), 2 if 200 < h < 400 else 3) for s in both])
        cv2.imwrite(f"{SCRATCH}{level}_{v}.png", im[..., ::-1])
        print(v, im.shape, flush=True)


def sheet():
    columns = []
    for v, words in (("near", "close"), ("side", "three-quarter"), ("face", "at 2 m")):
        im = cv2.imread(f"{SCRATCH}0_{v}.png")
        h = len(im) // 2
        for y, which in ((0, "today"), (h, "new, the mesh of eye.fit")):
            for colour, dx in ((0, 1), (0, -1), (255, 0)):
                cv2.putText(im, f"{which}, {words}", (14 + dx, y + 30 + dx), cv2.FONT_HERSHEY_SIMPLEX, 0.7, (colour,) * 3, 1, cv2.LINE_AA)  # fmt: skip
        columns.append(im)
    for q in range(93, 40, -3):
        data = cv2.imencode(".jpg", np.hstack(columns), [1, q])[1]
        if len(data) < 690_000:
            break
    data.tofile("docs/analysis/eyes/glutton-fitted.jpg")
    print(np.hstack(columns).shape, len(data) // 1024, "KB, quality", q)


def main():
    if sys.argv[1] == "measure":
        return measure()
    if sys.argv[1] == "sheet":
        return sheet()
    more = sys.argv[3:]
    draw(
        int(sys.argv[2]),
        *([int(more[0])] if more else []),
        *([more[1].split(",")] if len(more) > 1 else []),
    )


if __name__ == "__main__":
    main()
