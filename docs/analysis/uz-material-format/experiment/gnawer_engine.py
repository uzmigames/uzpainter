"""The Abyssal Gnawer in UzEngine: today's 2K, and 1K with and without the shared fine detail.

Everything is made from the finished files of Assets3D, which are only read: 1K maps, the plan,
the output of `UzPainter.exe detail`, the cooked textures, two views and the time of the GPU.

    python docs/analysis/uz-material-format/experiment/gnawer_engine.py <a new folder>

Run it from the root of the repository, with no other program on the GPU.
"""

from __future__ import annotations

import hashlib
import json
import shutil
import subprocess
import sys
from pathlib import Path
from statistics import median
from typing import Any

import cv2
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[4]))
from tools.consumers.uzengine_show import ENGINE, Camera, Piece, look_camera, show

ROOT = Path(__file__).resolve().parents[4]
PAINTER = ROOT / "zig-out/bin/UzPainter.exe"
TILES = ROOT / "assets/detail"
GNAWER = Path("G:/UzmiGames/Assets3D/Creatures/Demons/Abyssal Gnawer")
FINAL = GNAWER / "Final"
ID_MAP = GNAWER / "Project/00-Body/Stages/05-paint/a3/work/Body_PainterID.png"
NAME = "T_AbyssalGnawer_Body"
REGIONS: dict[str, tuple[tuple[int, int, int], str, float]] = {
    "skin": ((255, 190, 140), "skin", 1.0),
    "carapace": ((0, 255, 255), "crust", 1.0),
    "muscle": ((255, 0, 0), "vessels", 1.0),
    "teeth": ((255, 255, 0), "horn", 0.7),
    "horn": ((0, 255, 0), "horn", 0.8),
    "gum": ((255, 0, 255), "skin", 0.4),
    "lining": ((0, 0, 255), "vessels", 0.8),
    "tailring": ((255, 128, 0), "horn", 0.5),
}
VIEWS = {
    "face": look_camera(30, 5, (0.091, -0.397, 0.361), 0.5),
    "body": look_camera(60, 10, (0.10, 0.02, 0.42), 2.0),
}
FAR = Camera((900.0, -400.0, 220.0), (0.0, -10.0, 42.0), 30.0)  # 10 m away
PICTURE = (1280, 922)
ROWS = {"face": slice(0, 922), "body": slice(220, 780)}  # the sky above and below the body goes


def run(*command: str | Path) -> None:
    done = subprocess.run([str(part) for part in command], capture_output=True, text=True)
    if done.returncode != 0:
        raise RuntimeError(f"{command[0]} ended with {done.returncode}: {done.stderr[-1500:]}")


def named(path: Path) -> dict[str, str]:
    return {"file": path.as_posix(), "sha256": hashlib.sha256(path.read_bytes()).hexdigest()}


def one_k(out: Path) -> Path:
    """The four maps at 1024, averaged by `transfer`, cooked as `Plain.uzmat`."""
    mesh, maps, cooked = FINAL / "SKM_AbyssalGnawer.glb", out / "maps", out / "plain"
    run(PAINTER, "--threads", "8", "transfer", mesh, "--from", mesh, "--maps", FINAL,
        "--out", maps, "--size", "1024", "--normal-format", "opengl")  # fmt: skip
    run(PAINTER, "--threads", "8", "cook-uzengine", "--set", "Plain", "--out", cooked,
        "--normal-convention", "opengl", "--negative-z", "mirror",
        "--albedo", maps / f"{NAME}_BaseColor.png",
        "--normal", maps / f"{NAME}_Normal.png", "--orm", maps / f"{NAME}_ORM.png",
        "--emissive", maps / f"{NAME}_Emissive.png")  # fmt: skip
    return cooked / "Plain.uzmat"


def with_detail(out: Path, plain: Path) -> Path:
    """The same maps under the material that `detail` writes; its textures lie beside it."""
    maps, folder, linear = out / "maps", out / "detail", out / "linear"
    plan: dict[str, Any] = {
        "schema": "uz/detail-plan/1",
        "name": NAME,
        "mesh": named(FINAL / "SKM_AbyssalGnawer.glb"),
        "maps": {
            role: named(maps / f"{NAME}_{file}.png")
            for role, file in {
                "Albedo": "BaseColor",
                "Normal": "Normal",
                "ORM": "ORM",
                "Emissive": "Emissive",
            }.items()
        },
        "normal_green": "down",  # cook-uzengine stores it so
        "id_map": named(ID_MAP),
        "library": named(TILES / "library.json"),
        "regions": {
            region: {"colour": colour, "tile": tile, "amount": amount}
            for region, (colour, tile, amount) in REGIONS.items()
        },
        "engine": {"textures": ".", "tiles": "."},
    }
    (out / "plan.json").write_text(json.dumps(plan, indent=1), encoding="utf-8")
    run(PAINTER, "--threads", "8", "detail", "--plan", out / "plan.json", "--out", folder)
    for role in ("albedo", "normal", "orm", "emissive"):
        engine_name = "ORM" if role == "orm" else role.capitalize()
        shutil.copyfile(
            plain.parent / f"Plain_{role}.uztexture", folder / f"{NAME}_{engine_name}.uztexture"
        )
    # `cook-uzengine` has no place for plain numbers in four channels; the engine's cooker does.
    linear.mkdir()
    for picture in (*folder.glob("*.png"), *TILES.glob("T_Detail_*.png")):
        shutil.copyfile(picture, linear / picture.name)
    formats = {path.name: {"format": "BC7", "srgb": False} for path in linear.glob("*.png")}
    (out / "formats.json").write_text(json.dumps(formats), encoding="utf-8")
    run(ENGINE / "uzcook.exe", "--source", linear, "--output", out / "cook",
        "--formats", out / "formats.json", "--textures-only")  # fmt: skip
    for texture in linear.glob("*.uztexture"):
        shutil.copyfile(texture, folder / texture.name)
    return folder / f"{NAME}.uzmat"


def materials(out: Path) -> dict[str, Path]:
    plain = one_k(out)
    today = FINAL / "uzengine/Body.uzmat"
    return {"today, 2K": today, "1K + detail": with_detail(out, plain), "1K": plain}


def piece(material: Path) -> Piece:
    return Piece(FINAL / "uzengine/SKM_AbyssalGnawer.uzmesh", (material,))


def pictures(out: Path, versions: dict[str, Path]) -> Path:
    """The versions side by side: the face above, the body below."""
    rows = []
    for view, camera in VIEWS.items():
        row = []
        for number, (label, material) in enumerate(versions.items()):
            path = show([piece(material)], camera, out / f"{view}-{number}", PICTURE)
            image = np.asarray(cv2.imread(str(path)))[ROWS[view]].copy()
            for colour, width in (((0, 0, 0), 6), ((255, 255, 255), 2)):
                cv2.putText(image, label, (20, 48), cv2.FONT_HERSHEY_SIMPLEX, 1.3, colour, width)
            row.append(image)
        rows.append(np.hstack(row))
    sheet = out / "gnawer-engine.jpg"
    cv2.imwrite(str(sheet), np.vstack(rows), [cv2.IMWRITE_JPEG_QUALITY, 72])
    return sheet


def cost(out: Path, versions: dict[str, Path], rounds: int = 3) -> dict[str, dict[str, float]]:
    """Milliseconds of the GPU by pass at 1920 x 1080: the median of the rounds, taken in turns."""
    times: dict[str, list[dict[str, float]]] = {}
    for turn in range(rounds):
        for view, camera in {"near": VIEWS["face"], "10 m": FAR}.items():
            for number, (label, material) in enumerate(versions.items()):
                folder = out / f"cost-{view.replace(' ', '')}-{number}-{turn}"
                options = [f"--run-manifest={folder / 'run.json'}", "--frames=900"]
                show([piece(material)], camera, folder, (1920, 1080), options=options)
                manifest = json.loads((folder / "run.json").read_text(encoding="utf-8"))
                times.setdefault(f"{view}, {label}", []).append(manifest["gpu_ms"])
    return {
        name: {key: round(median(one.get(key, 0.0) for one in runs), 4) for key in runs[0]}
        for name, runs in times.items()
    }


def main(folder: str) -> None:
    out = Path(folder).resolve()
    out.mkdir(parents=True)
    versions = materials(out)
    print(pictures(out, versions))
    print(json.dumps(cost(out, versions), indent=1))


if __name__ == "__main__":
    main(sys.argv[1])
