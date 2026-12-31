"""The paint plan of a creature's work folder (`MIGRATIONS.md` M16).

    python -m adapters.assets3d plan WORK --out PLAN.json

`WORK` is the folder of Assets3D's `Pipeline/creature/uz_paint.py`: `lane.json` names the paint
attempt, the bake, the legend and the size of the creature, `stack.json` its regions, layers and
glows. The plan holds both in the form `UzPainter.exe paint` reads (`src/python/PAINT.md`), so that
one process paints any number of regions. Nothing is painted here, and no project is opened.

Prints the plan's path and the project it belongs to as JSON.
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
from typing import Any

from adapters.assets3d import client

ROOT_MARK = Path("Pipeline/creature/uz_paint.py")
# The reference program's names of the baked maps, and the ends of the files `bake_stage.py` writes.
BAKED = {
    "Normal": "Normal",
    "AO": "AO",
    "WorldSpaceNormal": "WorldNormal",
    "Position": "Position",
    "Curvature": "Curvature",
    "Thickness": "Thickness",
    "ID": "ID",
}
# `uz_paint.py`'s "Seam fallback", under every region.
BASE = {"color": [62, 46, 44], "rough": 0.7, "metal": 0.0, "emissive": [0, 0, 0]}


def read(path: Path) -> dict[str, Any]:
    try:
        document = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise client.HostError(f"{path}: {error}") from error
    if not isinstance(document, dict):
        raise client.HostError(f"{path} is not a JSON object")
    return document


def one(folder: Path, pattern: str) -> Path:
    found = sorted(folder.glob(pattern))
    if len(found) != 1:
        raise client.HostError(f"{folder / pattern}: {len(found)} files, expected 1")
    return found[0]


def plan_of(work: Path) -> tuple[dict[str, Any], Path]:
    """The plan of `work` and the project file `uz_paint.py` keeps for it."""
    work = work.resolve()
    root = next((p for p in work.parents if (p / ROOT_MARK).is_file()), None)
    if root is None:
        raise client.HostError(f"{work} is not inside an Assets3D folder ({ROOT_MARK} not found)")
    lane, stack = read(work / "lane.json"), read(work / "stack.json")
    missing = [key for key in ("name", "attempt", "bake", "legend", "extent_m") if key not in lane]
    if missing:
        raise client.HostError(f"{work / 'lane.json'} has no {', '.join(missing)}")
    attempt, bake = root / lane["attempt"], root / lane["bake"]
    creature = next((p.parent for p in attempt.parents if p.name == "Project"), None)
    if creature is None:
        raise client.HostError(f"the attempt is not inside a Project folder: {attempt}")
    swatches = root / lane["swatches"] if "swatches" in lane else creature / "Concept/Swatches"
    baked = {usage: one(bake / "maps", f"*_{end}.png") for usage, end in BAKED.items()}
    if "id_map" in lane:  # a repaired copy of the baked ID
        baked["ID"] = root / lane["id_map"]
    legend = read(root / lane["legend"])["layers"]
    plan = {
        "schema": "uzpainter/paint/1",
        "name": lane["name"],
        "mesh": one(bake / "export", "*_Low.fbx").as_posix(),
        "texture_set": lane.get("set", "Body"),
        "extent_cm": lane["extent_m"] * 100,
        "mesh_maps": {usage: path.as_posix() for usage, path in baked.items()},
        "swatches": swatches.as_posix(),
        "masks": (attempt / "work").as_posix(),
        "ids": {layer["colour"]: layer["rgb"] for layer in legend},
        "base": BASE,
        **stack,
    }
    return plan, attempt / f"{lane['name']}.uzp"


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(prog="python -m adapters.assets3d plan")
    parser.add_argument("work", type=Path, help="the folder with lane.json and stack.json")
    parser.add_argument("--out", type=Path, required=True, help="the plan to write")
    given = parser.parse_args(argv)
    plan, project = plan_of(given.work)
    given.out.write_text(json.dumps(plan, indent=1, ensure_ascii=False), encoding="utf-8")
    print(json.dumps({"plan": str(given.out.resolve()), "project": str(project)}))
    return client.OK
