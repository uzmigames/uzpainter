"""The adapter's `plan` entry (`adapters/assets3d/creature_plan.py`, MIGRATIONS.md M16): a work
folder of Assets3D's creature painting as one paint plan."""

from __future__ import annotations

import json
from pathlib import Path
from typing import Any

import pytest

from adapters.assets3d import layer_stack

STAGES = "Creatures/Gnawer/Project/00-Body/Stages"
LAYERS = [{"type": "fill", "label": "Tone", "color": [90, 40, 30], "op": 0.5}]
STACK = {
    "tolerance": 0.05,
    "comment": "kept",
    "regions": [{"name": "Skin", "id": "red", "reference_piece": "a", "layers": LAYERS}],
    "glow": [],
}


@pytest.fixture
def work(tmp_path: Path) -> Path:
    """A creature's folders as `Pipeline/creature` leaves them."""
    files = [f"{STAGES}/04-bake/a1/export/Gnawer_Low.fbx", "Pipeline/creature/uz_paint.py"]
    for name in ("Normal", "AO", "WorldNormal", "Position", "Curvature", "Thickness", "ID"):
        files.append(f"{STAGES}/04-bake/a1/maps/Gnawer_Body_{name}.png")
    for name in files:
        path = tmp_path / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.touch()
    legend = tmp_path / "legend.json"
    legend.write_text(json.dumps({"layers": [{"colour": "red", "rgb": [255, 0, 0]}]}))
    lane = {
        "name": "Gnawer",
        "attempt": f"{STAGES}/05-paint/a1",
        "bake": f"{STAGES}/04-bake/a1",
        "legend": "legend.json",
        "extent_m": 1.25,
    }
    folder = tmp_path / "Creatures/Gnawer/Temp/paint"
    folder.mkdir(parents=True)
    (folder / "lane.json").write_text(json.dumps(lane))
    (folder / "stack.json").write_text(json.dumps(STACK))
    return folder


def plan(work: Path, capsys: pytest.CaptureFixture[str]) -> tuple[int, dict[str, Any]]:
    status = layer_stack.main(["plan", str(work), "--out", str(work / "plan.json")])
    reply: dict[str, Any] = json.loads(capsys.readouterr().out)
    return status, reply


def test_a_work_folder_is_one_plan(
    work: Path, tmp_path: Path, capsys: pytest.CaptureFixture[str]
) -> None:
    status, reply = plan(work, capsys)
    assert status == 0
    stages = tmp_path / STAGES
    assert Path(reply["project"]) == stages / "05-paint/a1/Gnawer.uzp"
    made = json.loads(Path(reply["plan"]).read_text(encoding="utf-8"))
    assert {key: made[key] for key in STACK} == STACK
    assert made["ids"] == {"red": [255, 0, 0]} and made["extent_cm"] == 125
    assert Path(made["mesh"]) == stages / "04-bake/a1/export/Gnawer_Low.fbx"
    maps = {usage: Path(path).name for usage, path in made["mesh_maps"].items()}
    assert len(maps) == 7 and maps["WorldSpaceNormal"] == "Gnawer_Body_WorldNormal.png"
    assert Path(made["masks"]) == stages / "05-paint/a1/work"
    assert Path(made["swatches"]) == tmp_path / "Creatures/Gnawer/Concept/Swatches"
    assert not Path(reply["project"]).exists(), "nothing is painted"


def test_the_work_folder_names_its_own_id_map_set_and_swatches(
    work: Path, tmp_path: Path, capsys: pytest.CaptureFixture[str]
) -> None:
    lane = json.loads((work / "lane.json").read_text())
    lane |= {"id_map": "fixed/ID.png", "set": "Cleaver", "swatches": "shared/Swatches"}
    (work / "lane.json").write_text(json.dumps(lane))
    made = json.loads(Path(plan(work, capsys)[1]["plan"]).read_text(encoding="utf-8"))
    assert Path(made["mesh_maps"]["ID"]) == tmp_path / "fixed/ID.png"
    assert made["texture_set"] == "Cleaver"
    assert Path(made["swatches"]) == tmp_path / "shared/Swatches"


def test_what_a_plan_lacks_is_named(work: Path, capsys: pytest.CaptureFixture[str]) -> None:
    for path in work.parents[1].glob("Project/00-Body/Stages/04-bake/a1/maps/*_AO.png"):
        path.unlink()
    status, reply = plan(work, capsys)
    assert status != 0 and "_AO.png" in reply["error"]["message"]
    (work / "lane.json").write_text(json.dumps({"name": "Gnawer"}))
    assert "attempt, bake, legend, extent_m" in plan(work, capsys)[1]["error"]["message"]
    assert not (work / "plan.json").exists()
