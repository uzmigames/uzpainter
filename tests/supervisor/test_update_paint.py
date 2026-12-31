"""`UzPainter.exe update` (`src/python/PAINT.md` §5; task phase6_update-accepted-paint): a copy of a
painted project with the current version of UzPainter's own masks.

CPU only. A project of the current masks is the reference: the updated copy exports its bytes."""

from __future__ import annotations

import json
import subprocess
from pathlib import Path
from typing import Any

import cv2
import numpy as np
import pytest

from tests.python.conftest import PLANE

Json = dict[str, Any]
FIRST, SECOND = (f"uzasset://production-mask/dirt-cavities@{version}" for version in (1, 2))

# The mask of the layer "Dirt" as a program of the time of version 1 inserted it.
AGE = f"""
import sys
from uzpainter_native import layerstack as ls, project, textureset as ts
project.open(sys.argv[1])
groups = ls.get_root_layer_nodes(ts.get_active_stack())
[skin] = [node for node in groups if node.get_name() == "Skin"]
[dirt] = [node for node in skin.sub_layers() if node.get_name() == "Dirt"]
for effect in dirt.mask_effects():
    ls.delete_node(effect)
at = ls.InsertPosition.inside_node(dirt, ls.NodeStack.Mask)
ls.insert_production_mask(at, "{FIRST}")
project.save()
"""


def run(painter: Path, *arguments: str | Path) -> subprocess.CompletedProcess[str]:
    command = [str(painter), *map(str, arguments)]
    return subprocess.run(command, capture_output=True, text=True, timeout=300, check=False)


def done(painter: Path, *arguments: str | Path) -> Json:
    result = run(painter, *arguments)
    assert result.returncode == 0, result.stdout + result.stderr
    report: Json = json.loads(result.stdout)
    return report


@pytest.fixture
def painted(painter: Path, tmp_path: Path) -> Path:
    """The folder with a plane painted with the current masks, `new.uzp`, and its maps, `new`."""
    ids = np.zeros((256, 256, 3), np.uint8)
    ids[:, :128, 2] = ids[:, 128:, 0] = 255  # as OpenCV writes it, blue first: red, then blue
    grain = np.random.default_rng(1).integers(0, 256, (256, 256), np.uint8)
    soft = cv2.GaussianBlur(grain, (0, 0), 6)
    maps = {"id": ids, "ao": cv2.normalize(soft, soft.copy(), 60, 255, cv2.NORM_MINMAX)}
    maps["curvature"] = cv2.GaussianBlur(grain, (0, 0), 2)
    for name, values in maps.items():
        assert cv2.imwrite(str(tmp_path / f"{name}.png"), values)
    (tmp_path / "plane.obj").write_bytes(PLANE.read_bytes())
    dirt = {"type": "fill", "label": "Dirt", "color": [10, 200, 30], "rough": 0.9}
    dirt["mask"] = {"type": "smart_mask", "name": "Dirt Cavities"}
    skin = {"type": "fill", "label": "Flesh", "color": [200, 120, 90], "rough": 0.4}
    horn = {"type": "fill", "label": "Bone", "color": "#9E886A", "rough": 0.6}
    plan = {
        "schema": "uzpainter/paint/1",
        "name": "Plane",
        "mesh": "plane.obj",
        "size": 256,
        "mesh_maps": {"ID": "id.png", "AO": "ao.png", "Curvature": "curvature.png"},
        "regions": [
            {"name": "Skin", "id": "#FF0000", "layers": [skin, dirt]},
            {"name": "Horn", "id": "#0000FF", "layers": [horn]},
        ],
    }
    file = tmp_path / "plan.json"
    file.write_text(json.dumps(plan), encoding="utf-8")
    done(painter, "paint", file, "--out", tmp_path / "new.uzp", "--maps", tmp_path / "new")
    return tmp_path


def masks_of(maps: Path) -> set[str]:
    """What the receipt says of the own masks."""
    [receipt] = (maps / "generations").glob("*/receipt.json")
    listed = json.loads(receipt.read_text(encoding="utf-8"))["uncertified"]
    return {use["what"] for use in listed if "own mask" in use["what"]}


def test_an_old_paint_gets_the_current_masks_in_a_copy(painter: Path, painted: Path) -> None:
    """1.1 to 1.3: the copy exports what a new paint does, the old file keeps its bytes and its
    texels, both receipts name the version, and the report says where the maps changed."""
    old = painted / "old.uzp"
    old.write_bytes((painted / "new.uzp").read_bytes())
    script = painted / "age.py"
    script.write_text(AGE, encoding="utf-8")
    aged = run(painter, "run", script, old)
    assert aged.returncode == 0 and '"status":"ok"' in aged.stdout, aged.stdout + aged.stderr
    before = old.read_bytes()
    config = painted / "config.json"
    maps = [
        {
            "fileName": "$textureSet_BaseColor",
            "channels": [
                {"destChannel": c, "srcChannel": c, "srcMapType": "documentMap"}
                | {"srcMapName": "baseColor"}
                for c in "RGB"
            ],
        }
    ]
    parameters = {"fileFormat": "png", "bitDepth": "8", "sizeLog2": 8}
    parameters |= {"paddingAlgorithm": "infinite", "dithering": False}
    [name] = {p.name.removesuffix("_BaseColor.png") for p in (painted / "new").glob("*_Base*.png")}
    settings = {
        "exportShaderParams": False,
        "exportPath": str(painted / "old"),
        "defaultExportPreset": "one",
        "exportPresets": [{"name": "one", "maps": maps}],
        "exportList": [{"rootPath": name}],
        "exportParameters": [{"parameters": parameters}],
    }
    config.write_text(json.dumps(settings), encoding="utf-8")
    identity = ("--app-version", "test", "--build", "test")
    published = done(painter, "export", old, "--config", config, *identity)
    assert published["files"]
    [base] = (painted / "old/generations").glob("*/files/**/*_BaseColor.png")
    (painted / "old" / base.name).write_bytes(base.read_bytes())
    assert masks_of(painted / "old") == {
        "UzPainter's own mask 'dirt-cavities', version 1 (version 2 has replaced it)"
    }

    names = painted / "names.json"
    names.write_text('{"Skin": "#FF0000", "Horn": "#0000FF"}', encoding="utf-8")
    compare = ("--against", painted / "old", "--names", names)
    report = done(
        painter, "update", old, "--out", painted / "out.uzp", "--maps", painted / "out", *compare
    )
    [updated] = report["updated"]
    assert (updated["layer"], updated["from"], updated["to"]) == ("Dirt", FIRST, SECOND)
    assert old.read_bytes() == before
    assert masks_of(painted / "out") == {"UzPainter's own mask 'dirt-cavities', version 2"}
    files = sorted(p.name for p in (painted / "new").glob("*.png"))
    assert len(files) == 5 and files == sorted(report["maps"]["files"])
    for file in files:
        assert (painted / "out" / file).read_bytes() == (painted / "new" / file).read_bytes(), file

    unreal = ("--maps", painted / "unreal", "--normal", "directx")
    done(painter, "update", old, "--out", painted / "unreal.uzp", *unreal)
    [receipt] = (painted / "unreal" / "generations").glob("*/receipt.json")
    assert "Normal_DirectX" in receipt.read_text(encoding="utf-8")

    [(file, changed)] = report["changed"].items()
    assert file == f"{name}_BaseColor.png"
    first, second = (cv2.imread(str(painted / folder / file)) for folder in ("old", "out"))
    assert first is not None and second is not None
    apart = np.abs(first.astype(int) - second.astype(int)).max(axis=2)
    [skin] = changed["regions"]
    assert skin["name"] == "Skin" and changed["elsewhere"]["changed"] == 0
    assert skin["changed"] == pytest.approx((apart[:, :128] > 0).mean(), abs=1e-6)
    assert skin["mean"] == pytest.approx(apart[:, :128].mean(), abs=1e-3)
    assert skin["most"] == apart.max() > 0 and (apart[:, 128:] == 0).all()


def test_a_current_paint_is_left_alone(painter: Path, painted: Path) -> None:
    """1.2: nothing to update writes nothing; a file that exists and options without their folder
    are refused."""
    out = painted / "out.uzp"
    report = done(painter, "update", painted / "new.uzp", "--out", out, "--maps", painted / "out")
    assert report["updated"] == [] and report["project"] is None and "maps" not in report
    assert not out.exists() and not (painted / "out").exists()
    exists = run(painter, "update", painted / "new.uzp", "--out", painted / "new.uzp")
    assert exists.returncode == 1 and "is a new file" in exists.stderr
    for alone in (
        ("--against", painted / "new"),
        ("--size", "256"),
        ("--normal", "directx"),
    ):
        usage = run(painter, "update", painted / "new.uzp", "--out", out, *alone)
        assert usage.returncode == 2 and "--maps" in usage.stderr
