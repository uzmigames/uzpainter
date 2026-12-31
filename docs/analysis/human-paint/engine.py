"""The painted head as UzEngine draws it, with its skin model: the picture the game will show.

    python docs/analysis/human-paint/engine.py <new folder> [view ...]

Reads the maps of `skin.py` and the mesh of the man, cooks both, and draws each view of `skin.py`
from the camera of the concept. The light is a soft lamp above the camera, which throws shadows,
and a grey room round it. PYTHONPATH: this repository."""

import json
import shutil
import struct
import subprocess
import sys
from collections.abc import Sequence
from pathlib import Path
from typing import Any

import cv2
import numpy as np
from place import Array
from project import OUT
from skin import LOOK, NEW, read, soft, views

from tools.consumers.uzengine_show import ENGINE, Camera, Piece, _run, look_camera, project

PARTS = ("Head", "Body", "Linen", "Eye_L", "Eye_R")
COLOUR, METAL, ROUGH, NORMAL, AO = 0, 1, 2, 3, 6  # inputs of PBROutput
FLESH: dict[str, Any] = {"meanFreePathDistance": 0.367}
# degrees; `wide` softens the shadow
SUN = {"turn": -12.0, "lift": 32.0, "power": 1.7, "wide": 20.0}
# without a map of the thickness all of the skin counts as thin: no light through it
THROUGH = [0.0, 0.0, 0.0]
ROOM = 1.15
EXPOSURE = 1.0
SKIN = str(OUT / "skin_{}_{{}}.png")


def piece(path: Path, number: int) -> Path:
    """One slot of the man as a GLB of its own: `uzmesh.exe` takes only the first mesh."""
    raw = (OUT / "skin_today.glb").read_bytes()
    size = struct.unpack("<I", raw[12:16])[0]
    head, blob = json.loads(raw[20 : 20 + size]), raw[28 + size :]
    prim = head["meshes"][0]["primitives"][number]
    names = {k: prim["attributes"][k] for k in ("POSITION", "NORMAL", "TEXCOORD_0")}
    accessors, views_, out = [], [], b""
    for i in (*names.values(), prim["indices"]):
        a = dict(head["accessors"][i])
        v = head["bufferViews"][a["bufferView"]]
        item = {5126: 4, 5125: 4, 5123: 2}[a["componentType"]]
        wide = item * {"SCALAR": 1, "VEC2": 2, "VEC3": 3}[a["type"]] * a["count"]
        at = v.get("byteOffset", 0) + a.pop("byteOffset", 0)
        views_.append({"buffer": 0, "byteOffset": len(out), "byteLength": wide})
        out += blob[at : at + wide]
        out += b"\0" * (-len(out) % 4)
        accessors.append({**a, "bufferView": len(accessors)})
    parts = {"attributes": {k: i for i, k in enumerate(names)}, "indices": 3, "material": 0}
    document = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"name": path.stem, "mesh": 0}],
        "meshes": [{"primitives": [parts]}],
        "materials": [{"name": path.stem}],
        "accessors": accessors,
        "bufferViews": views_,
        "buffers": [{"byteLength": len(out)}],
    }
    text = json.dumps(document).encode()
    text += b" " * (-len(text) % 4)
    top = struct.pack("<IIIII", 0x46546C67, 2, 28 + len(text) + len(out), len(text), 0x4E4F534A)
    path.write_bytes(top + text + struct.pack("<II", len(out), 0x004E4942) + out)
    return path


def material(out: Path, part: str, maps: str, flesh: dict[str, Any] | None) -> Path:
    """The set of one part, cooked by UzPainter; skin gets the flesh of the engine."""
    command = [str(Path(LOOK).resolve()), "cook-uzengine", "--set", part, "--out", str(out)]
    command += ["--normal-convention", "opengl", "--negative-z", "mirror"]
    for word, kind in (("albedo", "BaseColor"), ("normal", "Normal"), ("orm", "ORM")):
        command += [f"--{word}", maps.format(kind)]
    subprocess.run(command, check=True, stdout=subprocess.DEVNULL)
    path = out / f"{part}.uzmat"
    if flesh is not None:
        graph = json.loads(path.read_text(encoding="utf-8"))
        graph["shadingModel"] = "SubsurfaceProfile"
        graph["shading"] = {"subsurfaceColor": THROUGH, "skin": flesh}
        path.write_text(json.dumps(graph, indent=1), encoding="utf-8")
    return path


def room(path: Path) -> None:
    """A grey room: light from above and from the camera's side, a grey wall behind, and the
    window that the eyes of the concept show. Its front is the middle of the picture."""
    v, u = np.mgrid[0:256, 0:512]
    lift, turn = 90 - (v + 0.5) / 256 * 180, (u + 0.5) / 512 * 360 - 180
    front = 0.5 + 0.5 * np.cos(np.radians(turn))
    sky = 0.40 + 0.75 * front * soft(lift, -5, 50) + 0.35 * soft(lift, 30, 80)
    sky -= 0.22 * soft(-lift, 5, 50)
    sky += 9 * soft(-np.abs(turn + 3), -9, -5) * soft(-np.abs(lift - 16), -7, -4)
    cv2.imwrite(str(path), np.dstack([sky] * 3).astype(np.float32))


def cameras() -> dict[str, Camera]:
    """The views of `skin.py`; its table is .72 as high as wide, these pictures are square."""
    return {k: look_camera(a, e, tuple(m), w * 0.72, 1.0) for k, (a, e, m, w) in views().items()}


def build(out: Path, maps: str = SKIN, flesh: dict[str, Any] | None = None) -> Path:
    """The project of the man. `maps` is the place of the maps of the skin, part and kind left
    open; `flesh` the skin's part of the `.uzmat`, whose "fine" and "parts" are paths here."""
    out.mkdir(parents=True, exist_ok=True)
    found = []
    flesh = dict(FLESH if flesh is None else flesh)
    extra = [Path(flesh[k]) for k in ("fine", "parts") if k in flesh]
    flesh |= {k: Path(flesh[k]).name for k in ("fine", "parts") if k in flesh}
    for i, part in enumerate(PARTS):
        skin = part in ("Head", "Body")
        of = maps.format(part) if skin else str(NEW / f"preview_{part}_{{}}.png")
        some = flesh if part == "Head" else {k: v for k, v in flesh.items() if k != "parts"}
        mesh = piece(out / f"{part}.glb", i)
        found.append(Piece(mesh, (material(out, part, of, some if skin else None),)))
    path = project(found, cameras()["front"], out / "show")
    for file in extra:
        shutil.copyfile(file, path.parent / "content" / file.name)
    return path


def light(path: Path) -> None:
    """The lamp and the room, in place of the sun and the sky of the project."""
    content = path.parent / "content"
    room(content / "Room.hdr")
    scene = json.loads((content / "show.uzscene").read_text(encoding="utf-8"))
    ours = ("Sun", "Sky", "SkyLight", "Lamp", "Room")
    scene["entities"] = [e for e in scene["entities"] if e["name"] not in ours]
    zero = {"position": [0, 0, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1]}
    lamp = {
        "type": "directional",
        "color": [1, 0.97, 0.93],
        "intensity": SUN["power"],
        "light_source_angle": SUN["wide"],
    }
    turn = {**zero, "position": [0, 0, 900], "rotation": [-SUN["lift"], SUN["turn"], 0]}
    round_ = {"source_type": 1, "cubemap_path": "Room.hdr", "intensity": ROOM}
    round_ |= {"lower_hemisphere_is_black": False}
    scene["entities"] += [
        {"name": "Lamp", "components": {"transform": turn, "light": lamp}},
        {"name": "Room", "components": {"transform": zero, "sky_light": round_}},
    ]
    (content / "show.uzscene").write_text(json.dumps(scene, indent=1), encoding="utf-8")


def shots(path: Path, names: Sequence[str], options: Sequence[str] = ()) -> dict[str, Array]:
    """The pictures of the views, 1254 pixels square as the concept."""
    got = {}
    for name in names:
        eye, picture = cameras()[name], path.with_name(f"{name}.png")
        command: list[str | Path] = [ENGINE / "uzengine.exe", f"--project={path}", "--hidden"]
        command += ["--frames=200", "--screenshot-frame=180", f"--screenshot={picture}"]
        command += ["--width=1254", "--height=1254", "--verbose"]
        command += ["--camera-pos=" + ",".join(f"{v:.4f}" for v in eye.position)]
        command += ["--camera-look=" + ",".join(f"{v:.4f}" for v in eye.look)]
        command += ["--cvar", "r.AutoExposure=0", "--cvar", f"r.Exposure={EXPOSURE}", *options]
        _run(command, path.parent, 600)
        got[name] = read(picture)
    return got


SPOTS = {  # patches of the close views, (x, y, half) in pixels of 1254: no line, no edge
    "lines": dict(forehead=(300, 470, 110), temple=(1100, 420, 100)),
    "cheek": dict(nose=(410, 860, 90), cheek=(960, 900, 110)),
    "mouth": dict(beard=(270, 500, 80), lip=(640, 740, 45), chin=(640, 1090, 100)),
}
BANDS = ((0.3, 1), (1, 3), (3, 8))  # mm


def bands(name: str, pic: Array) -> dict[str, Array]:
    """Lab of each patch of a close view, then the standard deviation of L, a, b by band."""
    small = cv2.resize(pic, (330, 330), interpolation=cv2.INTER_AREA)  # 4.4 pixels a mm
    lab = cv2.cvtColor((small / 255).astype(np.float32), cv2.COLOR_BGR2LAB)
    soft_ = {mm: cv2.GaussianBlur(lab, (0, 0), mm * 4.4 / 4) for pair in BANDS for mm in pair}
    got = {}
    for spot, at in SPOTS[name].items():
        x, y, h = (round(v * 330 / 1254) for v in at)
        cut = np.s_[y - h : y + h, x - h : x + h]
        rows = [np.median(lab[cut], (0, 1))]
        got[spot] = np.array(rows + [(soft_[a] - soft_[b])[cut].std((0, 1)) for a, b in BANDS])
    return got


if __name__ == "__main__":
    place = build(Path(sys.argv[1]))
    light(place)
    shots(place, sys.argv[2:] or list(views()))
