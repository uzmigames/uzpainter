"""The whole finished Glutton: `UzPainter.exe look` beside UzEngine, the same camera.

    python docs/analysis/uzengine-check/glutton.py <new folder>

Writes glutton.jpg. PYTHONPATH: this repository. Assets3D is only read.
"""

import json
import shutil
import subprocess
import sys
from pathlib import Path

import cv2
import numpy as np

from tools.consumers.uzengine_show import Light, Piece, look_camera, show

FINAL = Path("G:/UzmiGames/Assets3D/Creatures/Demons/Abyssal Glutton/Final")
PAINTER = Path("zig-out/release/bin/UzPainter.exe").resolve()
VIEW = (0, 0, (0, 0, 1.5), 4.6)  # Azimuth, elevation, middle, width in metres.
WIDE = 1300


def main(folder):
    out = Path(folder)
    (out / "maps").mkdir(parents=True)
    for path in FINAL.glob("T_*Body_*.png"):
        shutil.copy(path, out / "maps")
    (out / "views.json").write_text(json.dumps({"front": VIEW}))
    look = [PAINTER, "look", FINAL / "SKM_AbyssalGlutton.fbx", "--maps", out / "maps"]
    look += ["--out", out / "look", "--views", out / "views.json", "--size", str(WIDE)]
    subprocess.run(look, check=True, stdout=subprocess.DEVNULL)
    ours = cv2.imread(str(next((out / "look").rglob("*.png"))))
    piece = Piece(FINAL / "SKM_AbyssalGlutton.glb", (FINAL / "uzengine" / "Body.uzmat",))
    theirs = show(
        [piece],
        look_camera(*VIEW),
        out / "engine",
        (ours.shape[1], ours.shape[0]),
        light=Light((-22.0, 0.0, 200.0), sun=7.0, sky=1.4),
        options=("--cvar", "r.AutoExposure.Bias=0.7"),
    )
    cells = [ours, cv2.imread(str(theirs))]
    for im, words in zip(cells, ("UzPainter look", "UzEngine"), strict=True):
        spot, font = (18, 40), cv2.FONT_HERSHEY_SIMPLEX
        for colour, dx in ((0, 1), (0, -1), (255, 0)):
            at = (spot[0] + dx, spot[1] + dx)
            cv2.putText(im, words, at, font, 1.0, (colour,) * 3, 1, cv2.LINE_AA)
    for quality in range(93, 40, -3):
        data = cv2.imencode(".jpg", np.hstack(cells), [cv2.IMWRITE_JPEG_QUALITY, quality])[1]
        if len(data) < 880_000:
            break
    data.tofile("docs/analysis/uzengine-check/glutton.jpg")


if __name__ == "__main__":
    main(*sys.argv[1:])
