"""Writes the guide to the library of alphas, `docs/alphas/`: a picture and the use of each.

python -m tools.images.alpha_guide <UzPainter.exe>
"""

from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

import cv2

ROOT = Path(__file__).resolve().parents[2]
LIBRARY, GUIDE = ROOT / "assets" / "alphas", ROOT / "docs" / "alphas"
TILES = {"both": "all over a region", "along": "along a line", "no": "at a point"}
TOP = """# The library of alphas

Written by `tools/images/alpha_guide.py`; do not edit it by hand. How a paint plan uses them:
`src/python/PAINT.md`, section 10. The pictures are made by `UzPainter.exe alphas <word> --sheet
<file.png>`: relief under a light from the upper left. One that goes on over its own edges is drawn
two times over. The height is from the lowest to the highest place.
"""


def main(arguments: list[str]) -> int:
    if len(arguments) != 1:
        print(__doc__)
        return 2
    program = Path(arguments[0]).resolve()
    GUIDE.mkdir(exist_ok=True)
    text = TOP
    for kind in sorted(each for each in LIBRARY.iterdir() if each.is_dir()):
        sheet = GUIDE / f"{kind.name}.png"
        command = [str(program), "alphas", "--library", str(kind), "--sheet", str(sheet)]
        ran = subprocess.run(command, capture_output=True, check=True, encoding="utf-8")
        picture = cv2.imread(str(sheet))
        assert picture is not None
        cv2.imwrite(str(sheet.with_suffix(".jpg")), picture, [cv2.IMWRITE_JPEG_QUALITY, 85])
        sheet.unlink()
        title = kind.name.replace("_", " ")
        text += f"\n## {title}\n\n![{title}]({kind.name}.jpg)\n\n"
        text += "| Alpha | Width x length | Height | Laid | Use |\n|---|---|---|---|---|\n"
        for alpha in json.loads(ran.stdout)["alphas"]:
            size = f"{alpha['width_mm']:g} x {alpha['length_mm']:g} mm"
            high = f"{alpha['high_mm'] - alpha['low_mm']:.2g} mm"
            laid = TILES[alpha["tiles"]]
            text += f"| `{alpha['name']}` | {size} | {high} | {laid} | {alpha['use']} |\n"
    (GUIDE / "README.md").write_bytes(text.encode())
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
