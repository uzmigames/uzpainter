"""Check a UzEngine set against the PNG maps it was made from, as the engine would read it.

A set is the folder `UzPainter.exe cook-uzengine` writes: one `.uzmat` and its `.uztexture` files.
For every input of the material the texture and the channel its graph binds there are decoded, on
one small mip, and compared with the map that belongs on that input: base colour, metallic,
roughness, normal, emissive, ambient occlusion. A swapped texture, a changed channel order and a
normal map with the other green are each named by what the input really shows. The colour space is
checked twice, because the engine takes it from the name of the node
(`hlsl_material_translator.cpp`) and the file states it in its header.

UzEngine itself is not run: this says the files are right, not that a picture of them is.

    python -m tools.consumers.uzengine <set folder> --maps <PNG folder> --normal-convention opengl
"""

from __future__ import annotations

import argparse
import json
import struct
from collections.abc import Sequence
from pathlib import Path
from typing import Any

import cv2
import numpy as np
import numpy.typing as npt
from PIL import Image

Pixels = npt.NDArray[np.float32]

MAGIC = 0x5A585455
# `TextureFormat` of the engine's `uztexture_format.h`: Pillow's mode and decoder.
FORMATS = {3: ("RGB", (5, "BC5")), 4: ("RGBA", (7, "BC7"))}
# The node names whose texture the engine reads as sRGB.
SRGB_NODES = {"Albedo", "BaseColor", "Diffuse", "Emissive", "Fuzz", "Scatter"}
# Input of the `PBROutput` node: the map that belongs on it.
INPUTS = {
    0: "base colour",
    1: "metallic",
    2: "roughness",
    3: "normal",
    4: "emissive",
    6: "ambient occlusion",
}
COLOURS = {"base colour", "emissive"}
SIDE = 512  # The largest mip compared.
# Mean difference in 8-bit codes. Eleven finished creatures gave 0 to 4.2 for the right map; a
# normal with the other green gave 16 and more, two swapped channels 45 and more.
LIMIT = 6.0
TIE = 0.5  # Two candidates this close show the same: a flat map, black metal and black glow.


class BadSet(ValueError):
    """The folder cannot be checked: a file is missing or is not what its name says."""


def read_texture(path: Path) -> tuple[Pixels, bool]:
    """The largest mip of at most SIDE texels, in 8-bit codes, and whether the header says sRGB."""
    data = path.read_bytes()
    if len(data) < 64:
        raise BadSet(f"{path.name} is not a .uztexture file")
    magic, _, _, _, mips, kind, flags = struct.unpack_from("<7I", data)
    if magic != MAGIC or kind not in FORMATS:
        raise BadSet(f"{path.name} is not a BC5 or BC7 .uztexture file")
    for level in range(mips):
        offset, size, width, height = struct.unpack_from("<QQII", data, 64 + 24 * level)
        if max(width, height) <= SIDE:
            break
    mode, decoder = FORMATS[kind]
    blocks = data[offset : offset + size]
    image = np.asarray(Image.frombytes(mode, (width, height), blocks, "bcn", decoder))
    return image[..., :3].astype(np.float32), bool(flags & 1)


def read_map(maps: Path, name: str, size: tuple[int, int], colour: bool) -> Pixels | None:
    """The PNG `*_<name>.png` at `size`, in 8-bit codes. A colour is averaged in linear light."""
    found = sorted(maps.glob(f"*_{name}.png"))
    if len(found) > 1:
        raise BadSet(f"{maps} has {len(found)} maps named *_{name}.png")
    if not found:
        return None
    raw = cv2.imdecode(np.fromfile(found[0], np.uint8), cv2.IMREAD_UNCHANGED)
    if raw is None or raw.ndim != 3:
        raise BadSet(f"{found[0].name} is not a colour PNG")
    full = 65535 if raw.dtype == np.uint16 else 255
    values: npt.NDArray[Any] = raw[..., 2::-1].astype(np.float32) / full
    if colour:
        values = np.where(values <= 0.04045, values / 12.92, ((values + 0.055) / 1.055) ** 2.4)
    values = cv2.resize(values.astype(np.float32), size[::-1], interpolation=cv2.INTER_AREA)
    if colour:
        curve = 1.055 * np.maximum(values, 0) ** (1 / 2.4) - 0.055
        values = np.where(values <= 0.0031308, values * 12.92, curve)
    return np.asarray(values * 255, np.float32)


def candidates(maps: Path, size: tuple[int, int], directx: bool) -> dict[str, Pixels]:
    """What an input can show: every map of the set as the engine should get it, and the normal
    with the other green. The engine's normal is DirectX (green points down the V axis)."""
    result: dict[str, Pixels] = {}
    for label, name in (("base colour", "BaseColor"), ("emissive", "Emissive")):
        if (image := read_map(maps, name, size, colour=True)) is not None:
            result[label] = image
    result.setdefault("emissive", np.zeros((*size, 3), np.float32))
    orm = read_map(maps, "ORM", size, colour=False)
    normal = read_map(maps, "Normal", size, colour=False)
    if "base colour" not in result or orm is None or normal is None:
        raise BadSet(f"{maps} needs *_BaseColor.png, *_Normal.png and *_ORM.png")
    for channel, label in enumerate(("ambient occlusion", "roughness", "metallic")):
        result[label] = orm[..., channel]
    vector = normal / 127.5 - 1
    vector /= np.maximum(np.linalg.norm(vector, axis=-1, keepdims=True), 1e-6)
    as_given = (vector[..., :2] + 1) * 127.5
    turned = np.stack([as_given[..., 0], 255 - as_given[..., 1]], axis=-1)
    result["normal"] = as_given if directx else turned
    result["normal with the other green"] = turned if directx else as_given
    return result


def check(folder: Path, maps: Path, directx: bool) -> dict[str, Any]:
    """The report: `status`, `inputs` (what each shows, with its difference) and `problems`."""
    materials = sorted(folder.glob("*.uzmat"))
    if len(materials) != 1:
        raise BadSet(f"{folder} has {len(materials)} .uzmat files, one is needed")
    nodes = {n["id"]: n for n in json.loads(materials[0].read_text("utf-8"))["expressions"]}
    output = next((n for n in nodes.values() if n["type"] == "PBROutput"), None)
    if output is None:
        raise BadSet(f"{materials[0].name} has no PBROutput node")
    links = {link["pin"]: (nodes[link["srcExpr"]], link["srcPin"]) for link in output["inputs"]}

    textures: dict[str, tuple[Pixels, bool]] = {}
    known: dict[tuple[int, int], dict[str, Pixels]] = {}
    inputs: dict[str, Any] = {}
    problems: list[str] = []
    for pin, wanted in INPUTS.items():
        if pin not in links:
            problems.append(f"{wanted}: nothing is bound")
            continue
        node, source = links[pin]
        name = node["stringParams"]["texturePath"]
        if name not in textures:
            if not (folder / name).is_file():
                raise BadSet(f"{name} is bound to {wanted} and is not in {folder}")
            textures[name] = read_texture(folder / name)
        image, srgb = textures[name]
        size = (image.shape[0], image.shape[1])
        if size not in known:
            known[size] = candidates(maps, size, directx)
        shown = image if source == 0 else image[..., min(source, 3) - 1]
        apart = {}
        for label, other in known[size].items():
            if other.ndim == shown.ndim:
                bands = other.shape[-1] if other.ndim == 3 else None
                part = shown if bands is None else shown[..., :bands]
                apart[label] = float(np.abs(part - other).mean())
        nearest = min(apart, key=lambda label: apart[label])
        difference = apart.get(wanted)
        inputs[wanted] = {
            "texture": name,
            "channel": "rgb" if source == 0 else "rgba"[source - 1],
            "difference": None if difference is None else round(difference, 2),
        }
        if difference is None:
            problems.append(f"{wanted}: a {'colour' if source == 0 else 'single channel'} is bound")
        elif difference > apart[nearest] + TIE and apart[nearest] <= LIMIT:
            problems.append(f"{wanted}: shows the {nearest}")
        elif difference > LIMIT:
            problems.append(f"{wanted}: {difference:.1f} codes from its map, at most {LIMIT:g}")
        colour = wanted in COLOURS
        if srgb != colour:
            problems.append(f"{wanted}: {name} is marked {'sRGB' if srgb else 'linear'}")
        if (node["name"] in SRGB_NODES) != colour:
            read = "linear" if colour else "sRGB"
            problems.append(f"{wanted}: the engine reads a node named {node['name']} as {read}")
    return {"status": "fail" if problems else "pass", "inputs": inputs, "problems": problems}


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.partition("\n")[0])
    parser.add_argument("folder", type=Path)
    parser.add_argument("--maps", type=Path, required=True, help="the PNG maps it was made from")
    parser.add_argument("--normal-convention", choices=("opengl", "directx"), required=True)
    args = parser.parse_args(argv)
    try:
        report = check(args.folder, args.maps, args.normal_convention == "directx")
    except (BadSet, OSError, KeyError, json.JSONDecodeError) as error:
        report = {"status": "fail", "problems": [str(error)]}
    print(json.dumps(report, indent=1))
    return 0 if report["status"] == "pass" else 1


if __name__ == "__main__":
    raise SystemExit(main())
