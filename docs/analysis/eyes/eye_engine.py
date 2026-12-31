"""The Glutton's eyes in UzEngine, today's and the new ones, with what its material files can say.

    python docs/analysis/eyes/eye_engine.py <new folder> [height]

The pieces of the test mesh go to the engine as one GLB each, because `uzmesh.exe` takes only the
first mesh. The shade of the lids is a vertex colour, which `.uzmesh` does not carry: each eye gets
it as a texture in the UV of its pieces, multiplied into the colour and the occlusion in the
`.uzmat`. Writes glutton-engine.jpg, today's eyes above the new ones. PYTHONPATH as in
eye_fitted.py, and this repository.
"""

import json
import math
import struct
import subprocess
import sys
from dataclasses import replace
from pathlib import Path

import cv2
import numpy as np
from eye_fitted import FITTED, FLESH, IRIS, KNOB, SHARE, SOURCE, balls, fitted, today
from eye_show import HEADS
from scipy.interpolate import CubicHermiteSpline, griddata

from tools.consumers.uzengine_show import Light, Piece, look_camera, show

MAPS = Path(FITTED).parent
SIDE = 512
PAINTER = Path("zig-out/release/bin/UzPainter.exe").resolve()
COLOUR, ROUGH, NORMAL, OPACITY, AO = 0, 2, 3, 5, 6  # Inputs of PBROutput.
# Everything stands turned by this: the engine unpacks the normal of the iris wrongly where it lies
# in the plane of the world's X and Z, a line of black dots in an eye that looks at +X.
TURN = math.radians(50)
# The engine draws the wet edge without shadows; this stands in for the shadow of the lids.
UNDER_LID = 0.55
OPTIONS = ("--cvar", "r.AutoExposure.Bias=-0.2")


def cook(name, out, *maps):
    """The set `UzPainter.exe cook-uzengine` makes; returns its `.uzmat`."""
    command = [PAINTER, "cook-uzengine", "--set", name, "--out", out, "--normal-convention"]
    # The painted relief of the body turns inwards in a few creases, which BC5 cannot hold.
    command += ["opengl", "--negative-z", "mirror", *maps]
    subprocess.run(command, check=True, stdout=subprocess.DEVNULL)
    return Path(out) / f"{name}.uzmat"


def texture(number, name, path):
    return {
        "id": number,
        "type": "TextureSample",
        "name": name,
        "stringParams": {"texturePath": path},
    }


def times(number, a, b, kind):
    pins = [{"pin": k, "srcExpr": e, "srcPin": p, "type": kind} for k, (e, p) in enumerate((a, b))]
    return {
        "id": number,
        "type": "Multiply",
        "name": "Multiply",
        "inputs": pins,
        "outputs": [{"pin": 0, "type": kind}],
    }


def write(path, nodes, inputs, **settings):
    """A `.uzmat`: `inputs` is {input of PBROutput: (node, its output)}."""
    pins = [{"pin": k, "srcExpr": e, "srcPin": p} for k, (e, p) in inputs.items()]
    graph = {
        "version": 1,
        "name": path.stem,
        "domain": "Surface",
        "blendMode": "Opaque",
        "shadingModel": "DefaultLit",
        "expressions": [{"id": 1, "type": "PBROutput", "inputs": pins}, *nodes],
    }
    path.write_text(json.dumps({**graph, **settings}, indent=1), encoding="utf-8")
    return path


def shade_map(path, uv, shade):
    """The vertex colour drawn in the UV of its piece."""
    at = (np.stack(np.meshgrid(*[np.arange(SIDE)] * 2), -1) + 0.5) / SIDE
    uv, first = np.unique(uv.round(6), axis=0, return_index=True)
    im = griddata(uv, shade[first], at, "linear")
    im = np.where(np.isnan(im), griddata(uv, shade[first], at, "nearest"), im)
    cv2.imwrite(str(path), np.rint(255 * np.repeat(im[..., None], 3, 2)).astype(np.uint8))


def glb(path, p, n, uv, t):
    """One mesh of one slot, in the axes the points already have, turned by TURN."""
    c, s = math.cos(TURN), math.sin(TURN)
    p, n = (a @ np.array([[c, 0, -s], [0, 1, 0], [s, 0, c]]) for a in (p, n))
    who, t = np.unique(t, return_inverse=True)
    parts = [a[who].astype("<f4") for a in (p, n, uv)] + [t.reshape(-1).astype("<u4")]
    accessors, views, blob = [], [], b""
    for a, kind in zip(parts, ("VEC3", "VEC3", "VEC2", "SCALAR"), strict=True):
        views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": a.nbytes})
        numbers = 5125 if kind == "SCALAR" else 5126
        accessors.append(
            {"bufferView": len(accessors), "componentType": numbers, "count": len(a), "type": kind}
        )
        blob += a.tobytes()
    accessors[0] |= {"min": parts[0].min(0).tolist(), "max": parts[0].max(0).tolist()}
    at = {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}
    document = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"name": path.stem, "mesh": 0}],
        "meshes": [{"primitives": [{"attributes": at, "indices": 3, "material": 0}]}],
        "materials": [{"name": path.stem}],
        "accessors": accessors,
        "bufferViews": views,
        "buffers": [{"byteLength": len(blob)}],
    }
    text = json.dumps(document).encode()
    text += b" " * (-len(text) % 4)
    size = 28 + len(text) + len(blob)
    head = struct.pack("<IIIII", 0x46546C67, 2, size, len(text), 0x4E4F534A)
    path.write_bytes(head + text + struct.pack("<II", len(blob), 0x004E4942) + blob)
    return path


def finer(p, n, uv, t, eye, cuts=8):
    """The iris side of a ball with every triangle cut in `cuts` squared, on the same round profile.

    The engine finds the axis of the eye from the flat triangles but shades with the smooth normal:
    where the cornea has few rings, the depth of the iris jumps at each of them."""
    middle, look, _, _ = eye
    r = np.linalg.norm(uv - 0.5, axis=1) * 2 / SHARE
    rings, at = np.unique(r[t].round(2), return_index=True)
    at = t.reshape(-1)[at][rings < 1.2]
    lean, high = n[at] @ look, (p[at] - middle) @ look
    wide = np.linalg.norm(p[at] - middle - high[:, None] * look, axis=1)
    tall = CubicHermiteSpline(wide, high, -np.sqrt(1 - np.minimum(lean, 1) ** 2) / lean)
    mine = (r[t] < 1.17).all(1)
    k = [(a, b) for a in range(cuts + 1) for b in range(cuts + 1 - a)]
    of = {who: i for i, who in enumerate(k)}
    small = [(of[a, b], of[a + 1, b], of[a, b + 1]) for a, b in k if a + b < cuts]
    small += [(of[a + 1, b], of[a + 1, b + 1], of[a, b + 1]) for a, b in k if a + b < cuts - 1]
    share = np.array([(cuts - a - b, a, b) for a, b in k]) / cuts
    q, w = (np.einsum("ij,tjk->tik", share, a[t[mine]]).reshape(-1, a.shape[1]) for a in (p, uv))
    out = q - middle - ((q - middle) @ look)[:, None] * look
    far = np.linalg.norm(out, axis=1)
    m = look - tall(far, 1)[:, None] * out / np.maximum(far, 1e-9)[:, None]
    q = middle + out + tall(far)[:, None] * look
    c = np.array(small)[None] + len(k) * np.arange(mine.sum())[:, None, None] + len(p)
    m /= np.linalg.norm(m, axis=1)[:, None]
    joined = [np.concatenate(a) for a in ((p, q), (n, m), (uv, w), (t[~mine], c.reshape(-1, 3)))]
    return tuple(joined)


def linear(colour):
    c = np.array(colour) / 255
    return np.where(c > 0.04045, ((c + 0.055) / 1.055) ** 2.4, c / 12.92).tolist()


def encoded(c):
    return np.where(c > 0.0031308, 1.055 * c ** (1 / 2.4) - 0.055, 12.92 * c)


def film(path, shade, clear):
    """The wet edge: the engine draws a translucent slot without the graph, from the texture at the
    base colour alone, whose alpha is the cover. So the shade is in that texture already."""
    im = cv2.imread(str(path.parent / shade)).astype(float) / 255
    colour = encoded(im * UNDER_LID * np.array(linear(FLESH))[::-1])
    name = f"{path.stem}_BaseColor.png"
    cv2.imwrite(str(path.parent / name), np.rint(255 * np.dstack([colour, clear])).astype(np.uint8))
    nodes = [texture(2, "Albedo", name)]
    return write(path, nodes, {COLOUR: (2, 0), OPACITY: (2, 4)}, blendMode="Translucent")


def knob(path, shade, cut):
    """The knob: one wet colour under the shade, cut where its patch goes clear."""
    red, green, blue = linear(KNOB)
    nodes = [
        {
            "id": 2,
            "type": "ColorConstant",
            "name": "Flesh",
            "scalarParams": {"r": red, "g": green, "b": blue},
        },
        texture(3, "Shade", shade),
        texture(4, "Cut", cut),
        {"id": 5, "type": "ScalarConstant", "name": "Wet", "scalarParams": {"value": 0.15}},
        times(6, (2, 0), (3, 0), "float3"),
    ]
    inputs = {COLOUR: (6, 0), ROUGH: (5, 0), OPACITY: (4, 1), AO: (3, 1)}
    return write(path, nodes, inputs, blendMode="Masked")


def new(out, fine=True):
    """The pieces of the test Glutton with the new eyes; not `fine`: the balls as they are."""
    out.mkdir(parents=True)
    maps = {
        k: f"{MAPS}/Eye_Glutton_{r}.png"
        for k, r in (("albedo", "BaseColor"), ("normal", "Normal"), ("orm", "ORM"))
    }
    cook("Eye", out, *(word for k, path in maps.items() for word in (f"--{k}", path)))
    a = (np.arange(SIDE) + 0.5) / SIDE
    clear = np.tile(1 - a, (SIDE, 1))
    cut = np.clip((0.24 - np.hypot(a - 0.5, a[:, None] - 0.5)) / 0.08, 0, 1)
    cv2.imwrite(f"{out}/Cut.png", np.rint(255 * np.dstack([cut] * 4)).astype(np.uint8))
    eyes, found = balls(), []
    for name, p, n, uv, t, shade in fitted(0):
        if name == "Body":
            found.append(Piece(glb(out / "Body.glb", p, n, uv, t), (today_maps(out),)))
            continue
        part = name.removeprefix("Eye_Glutton").strip("_") or "Ball"
        near = np.argmin([np.linalg.norm(p[t].mean(1) - e[0], axis=1) for e in eyes], 0)
        for i, (_, _, radius, _) in enumerate(eyes):
            who = f"{part}_{i}"
            c = t[near == i]
            k = np.unique(c)
            shade_map(out / f"Shade_{who}.png", uv[k], shade[k])
            shape = finer(p, n, uv, c, eyes[i]) if part == "Ball" and fine else (p, n, uv, c)
            mesh = glb(out / f"{who}.glb", *shape)
            if part == "Edge":
                mat = film(out / f"{who}.uzmat", f"Shade_{who}.png", clear)
            elif part == "Knob":
                mat = knob(out / f"{who}.uzmat", f"Shade_{who}.png", "Cut.png")
            else:
                nodes = [
                    texture(2, "Albedo", "Eye_albedo.uztexture"),
                    texture(3, "Normal", "Eye_normal.uztexture"),
                    texture(4, "ORM", "Eye_orm.uztexture"),
                    texture(5, "Shade", f"Shade_{who}.png"),
                    times(6, (2, 0), (5, 0), "float3"),
                    times(7, (4, 1), (5, 1), "float"),
                ]
                iris = 100 * IRIS * radius  # Half its width, in centimetres.
                numbers = {
                    "eyeSpan": 2 * iris / SHARE,
                    "eyeIrisRadius": iris,
                    "eyeIrisDepth": 0.40 * iris,
                }
                inputs = {COLOUR: (6, 0), ROUGH: (4, 2), NORMAL: (3, 0), AO: (7, 0)}
                mat = write(
                    out / f"{who}.uzmat", nodes, inputs, shadingModel="Eye", shading=numbers
                )
            found.append(Piece(mesh, (mat,)))
    return found


def today_maps(out):
    """The finished Glutton's own set, made again from its PNG maps."""
    base = SOURCE.replace("SKM_AbyssalGlutton", "T_AbyssalGlutton_Body")
    roles = (
        ("albedo", "BaseColor"),
        ("normal", "Normal"),
        ("orm", "ORM"),
        ("emissive", "Emissive"),
    )
    words = (word for k, r in roles for word in (f"--{k}", f"{base}_{r}.png"))
    path = cook("Body", out, *words)
    path.write_text(json.dumps({**json.loads(path.read_text()), "twoSided": True}))
    return path


def views(names=("near", "side", "face")):
    """The cameras of glutton-fitted.jpg, as `look` writes them: Z up, the front at -Y."""
    head = HEADS["glutton"]
    middle = head["balls"][0]
    at = {
        "near": (middle, 0, 0, head["near"]),
        "side": (middle, *head["side"], head["near"]),
        "face": head["face"],
    }
    c, s = math.cos(-TURN), math.sin(-TURN)
    for name in names:
        (x, y, z), azimuth, elevation, tall = at[name]
        camera = look_camera(azimuth, elevation, (x, -z, y), tall * 4 / 3, 0.75)
        position, look = (
            (a * c - b * s, a * s + b * c, up) for a, b, up in (camera.position, camera.look)
        )
        yield name, replace(camera, position=position, look=look)


def main(out, height="600"):
    out, h = Path(out), int(height)
    p, n, uv, t, _ = today(0)[0]
    (out / "today").mkdir(parents=True)
    old = Piece(glb(out / "today" / "Body.glb", p, n, uv, t), (today_maps(out / "today"),))
    both = {"today": [old], "new": new(out / "new")}
    light = Light((-22.0, 0.0, 200.0 - math.degrees(TURN)), sun=7.0, sky=1.4)
    columns = []
    for (name, camera), words in zip(views(), ("close", "three-quarter", "at 2 m"), strict=True):
        cells = []
        for which, pieces in both.items():
            size = (h * 4 // 3, h)
            im = cv2.imread(
                str(
                    show(
                        pieces, camera, out / f"{name}-{which}", size, light=light, options=OPTIONS
                    )
                )
            )
            for colour, dx in ((0, 1), (0, -1), (255, 0)):
                spot, font = (14 + dx, 30 + dx), cv2.FONT_HERSHEY_SIMPLEX
                label = f"{which}, in UzEngine, {words}"
                cv2.putText(im, label, spot, font, 0.7, (colour,) * 3, 1, cv2.LINE_AA)
            cells.append(im)
        columns.append(np.vstack(cells))
    save(np.hstack(columns), "docs/analysis/eyes/glutton-engine.jpg")


def save(im, path):
    for quality in range(93, 40, -3):
        data = cv2.imencode(".jpg", im, [cv2.IMWRITE_JPEG_QUALITY, quality])[1]
        if len(data) < 880_000:
            break
    data.tofile(path)


if __name__ == "__main__":
    main(*sys.argv[1:])
