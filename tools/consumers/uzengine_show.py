"""One picture of finished pieces as UzEngine itself draws them.

`tools.consumers.uzengine` says whether the files of a set are right; this shows them in the
engine. It writes a project and a scene with the pieces, a sun, a sky and one camera, cooks a mesh
that is not a `.uzmesh` yet with the engine's own `uzmesh.exe`, runs `uzengine.exe` hidden and
returns the picture. A missing engine or a run without a picture is an error, never a pass.

Axes of the engine: centimetres, Z up; a GLB faces +X with its left side at -Y. `uzmesh.exe`
ignores the rotation an FBX gives its model, and an OBJ comes out with left and right changed and
black: send a GLB of one mesh.

    python -m tools.consumers.uzengine_show --piece body.glb Body.uzmat --out <new folder> \
        --camera 300,0,120 --look 0,0,100 --fov 30

The engine writes its log and its shader cache beside its own exe. `UZP_UZENGINE` names another
folder of the engine's programs.
"""

from __future__ import annotations

import argparse
import json
import math
import os
import shutil
import subprocess
from collections.abc import Sequence
from dataclasses import dataclass
from pathlib import Path
from typing import Any

ENGINE = Path(os.environ.get("UZP_UZENGINE", "G:/UzmiGames/UzEngine/runtime/build/bin"))
Vector = tuple[float, float, float]


class NoPicture(RuntimeError):
    """The engine is missing, refused a file or ended without a picture."""


@dataclass(frozen=True)
class Piece:
    """A mesh and its `.uzmat` files, one per slot; the textures lie beside each `.uzmat`."""

    mesh: Path
    materials: tuple[Path, ...]


@dataclass(frozen=True)
class Camera:
    position: Vector
    look: Vector
    fov: float = 30.0


def look_camera(
    azimuth: float, elevation: float, centre: Vector, width: float, height: float = 0.72
) -> Camera:
    """The camera of a view of `UzPainter.exe look`, which has no perspective: here from far away.

    `centre` is in metres with Z up and the front at -Y, as in the views table; `height` is the
    share of the width the picture is tall.
    """
    fov = 3.0
    far = 50 * width * height / math.tan(math.radians(fov / 2))
    a, e = math.radians(azimuth), math.radians(elevation)
    look = (-100 * centre[1], -100 * centre[0], 100 * centre[2])
    way = (math.cos(e) * math.cos(a), -math.cos(e) * math.sin(a), math.sin(e))
    x, y, z = (at + far * step for at, step in zip(look, way, strict=True))
    return Camera((x, y, z), look, fov)


@dataclass(frozen=True)
class Light:
    """The sun's pitch, roll and yaw in degrees, and the strength of the sun and of the sky."""

    rotation: Vector = (-25.0, 0.0, 215.0)
    sun: float = 10.0
    sky: float = 1.0


def _program(engine: Path, name: str) -> Path:
    path = engine / name
    if not path.is_file():
        raise NoPicture(f"UzEngine is not here: {path} is missing (UZP_UZENGINE names its folder)")
    return path


def _run(command: Sequence[str | Path], cwd: Path, timeout: float) -> str:
    flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
    name = Path(command[0]).name
    log = cwd / f"{name}.log"
    with log.open("w", encoding="utf-8") as stream:
        try:
            code = subprocess.run(
                [str(part) for part in command],
                cwd=cwd,
                stdout=stream,
                stderr=subprocess.STDOUT,
                timeout=timeout,
                creationflags=flags,
                check=False,
            ).returncode
        except subprocess.TimeoutExpired as error:
            raise NoPicture(f"{name} did not end in {timeout:.0f} s: {log}") from error
    text = log.read_text(encoding="utf-8", errors="replace")
    if code != 0:
        raise NoPicture(f"{name} ended with {code}: {log}\n{text[-1500:]}")
    return text


def _add(source: Path, content: Path) -> str:
    """Copy a file into the project; two different files of one name are an error."""
    target = content / source.name
    if target.exists() and target.read_bytes() != source.read_bytes():
        raise NoPicture(f"two different files are named {source.name}")
    shutil.copyfile(source, target)
    return source.name


def _material(path: Path, content: Path) -> dict[str, Any]:
    """Copy a `.uzmat` and its textures; the scene repeats the shading the file asks for."""
    graph = json.loads(path.read_text(encoding="utf-8"))
    for node in graph["expressions"]:
        if texture := node.get("stringParams", {}).get("texturePath"):
            _add(path.parent / texture, content)
    same = {key: graph[key] for key in ("shadingModel", "shading", "twoSided") if key in graph}
    return {"material_graph": _add(path, content), **same}


def project(
    pieces: Sequence[Piece],
    camera: Camera,
    out: Path,
    engine: Path = ENGINE,
    light: Light | None = None,
) -> Path:
    """Write the project of the pieces into the new folder `out`; returns its `.uzproject`."""
    cooker = _program(engine, "uzmesh.exe")
    light = light or Light()
    content = out / "content"
    content.mkdir(parents=True)
    entities: list[dict[str, Any]] = []

    def entity(name: str, position: Vector, rotation: Vector, **components: Any) -> None:
        transform = {"position": position, "rotation": rotation, "scale": (1, 1, 1)}
        entities.append({"name": name, "components": {"transform": transform, **components}})

    zero = (0.0, 0.0, 0.0)
    for number, piece in enumerate(pieces):
        mesh = f"{piece.mesh.stem}.uzmesh"
        if piece.mesh.suffix == ".uzmesh":
            _add(piece.mesh, content)
        else:
            command: list[str | Path] = [
                cooker,
                "--input",
                piece.mesh,
                "--output",
                content / mesh,
                "--no-lods",
            ]
            _run(command, out, 600)
        materials = [_material(path, content) for path in piece.materials]
        entity(f"Piece{number}", zero, zero, mesh={"asset": mesh}, materials=materials)
    sun = {"type": "directional", "color": (1, 1, 1), "intensity": light.sun}
    entity("Sun", (0, 0, 900), light.rotation, light=sun)
    entity("Sky", zero, zero, sky_atmosphere={})
    entity("SkyLight", zero, zero, sky_light={"intensity": light.sky})
    lens = {"fov": camera.fov, "near": 1, "far": 100000, "active": True}
    entity("Camera", camera.position, zero, camera=lens)
    scene = {"name": "show", "version": "1.0", "entities": entities}
    (content / "show.uzscene").write_text(json.dumps(scene, indent=1), encoding="utf-8")
    path = out / "show.uzproject"
    settings = {
        "name": "show",
        "version": "1.0",
        "engine_version": "0.2.0",
        "default_scene": "show.uzscene",
        "content_root": "content/",
        "render": {"backend": "dx12", "shader_model": "6_6", "vsync": False},
    }
    path.write_text(json.dumps(settings, indent=1), encoding="utf-8")
    return path


def show(
    pieces: Sequence[Piece],
    camera: Camera,
    out: Path,
    size: tuple[int, int] = (1024, 1024),
    engine: Path = ENGINE,
    light: Light | None = None,
    options: Sequence[str] = (),
) -> Path:
    """Run the engine on the pieces and return its picture, `out/show.png`."""
    program = _program(engine, "uzengine.exe")
    path = project(pieces, camera, out, engine, light)
    picture = out / "show.png"
    command: list[str | Path] = [
        program,
        f"--project={path}",
        "--hidden",
        "--frames=300",
        "--screenshot-frame=240",
        f"--screenshot={picture}",
        f"--width={size[0]}",
        f"--height={size[1]}",
        "--camera-pos=" + ",".join(f"{value:.4f}" for value in camera.position),
        "--camera-look=" + ",".join(f"{value:.4f}" for value in camera.look),
        "--verbose",
        *options,
    ]
    log = _run(command, out, 600)
    if not picture.is_file():
        raise NoPicture(f"uzengine.exe ended without a picture: {out / 'uzengine.exe.log'}")
    missing = [f"{m}" for p in pieces for m in p.materials if f"assigned: '{m.name}'" not in log]
    if missing:
        raise NoPicture(f"the engine did not take {', '.join(missing)}")
    return picture


def _vector(text: str) -> Vector:
    x, y, z = (float(part) for part in text.split(","))
    return x, y, z


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0] if __doc__ else None)
    parser.add_argument("--piece", nargs="+", action="append", required=True, type=Path)
    parser.add_argument("--camera", required=True, type=_vector)
    parser.add_argument("--look", required=True, type=_vector)
    parser.add_argument("--fov", type=float, default=30.0)
    parser.add_argument("--out", required=True, type=Path, help="a folder that does not exist yet")
    args = parser.parse_args(argv)
    pieces = [Piece(files[0], tuple(files[1:])) for files in args.piece]
    try:
        print(show(pieces, Camera(args.camera, args.look, args.fov), args.out))
    except NoPicture as error:
        parser.exit(1, f"{error}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
