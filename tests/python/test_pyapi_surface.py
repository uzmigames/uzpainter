"""`uzpainter_native.surface` (`src/surface/SURFACE.md`): the native functions over the tools
`masks` and `transfer`, whose results `tests/surface` compares with their formulas. CPU only, no
project."""

from __future__ import annotations

import json
from pathlib import Path

import cv2
import numpy as np

from tests.python.conftest import Run
from tests.python.test_pyapi_native import ok

SIZE = 64


def test_part_masks_of_a_recipe_or_its_file(run: Run, tmp_path: Path) -> None:
    got = ok(
        run("""
        from uzpainter_native import surface
        recipe = {"schema": "uzpainter/part-masks/1",
                  "masks": [{"name": "M_rim", "on": ["uzp_plane"], "rim": [0, 10], "linear": True}]}
        with open(WORK + "/masks.json", "w") as file:
            json.dump(recipe, file)
        report = surface.part_masks(PLANE, recipe, WORK + "/masks", size=64)
        read = surface.part_masks(PLANE, WORK + "/masks.json", WORK + "/again", size=64)
        result = {"report": report, "same": report["masks"] == read["masks"],
                  "refused": raises(surface.part_masks, PLANE, {"schema": "?"}, WORK + "/no"),
                  "missing": raises(surface.part_masks, WORK + "/none.obj", recipe, WORK + "/no"),
                  "written": os.path.exists(WORK + "/no")}
        """)
    )
    assert got["same"] is True and got["written"] is False
    assert got["refused"].startswith("ValueError: ")
    assert got["missing"].startswith("ValueError: ") and "none.obj" in got["missing"]
    assert got["report"] == json.loads((tmp_path / "masks" / "masks-report.json").read_text())
    rim = cv2.imread(str(tmp_path / "masks" / "M_rim.png"), cv2.IMREAD_UNCHANGED)
    assert rim is not None and rim.dtype == np.uint16 and rim.shape == (SIZE, SIZE)
    centre = np.abs(np.arange(SIZE) + 0.5 - SIZE / 2)
    away = 1 - np.maximum(centre[:, None], centre[None, :]) / (SIZE / 2)
    np.testing.assert_allclose(rim / 65535, away, atol=1 / 65535)


def test_transfer_maps_to_the_same_mesh(run: Run, tmp_path: Path) -> None:
    (tmp_path / "maps").mkdir()
    image = np.random.default_rng(1).integers(0, 256, (SIZE, SIZE, 3), np.uint8)
    assert cv2.imwrite(str(tmp_path / "maps" / "T_Plane_BaseColor.png"), image)
    got = ok(
        run("""
        from uzpainter_native import surface
        report = surface.transfer_maps(PLANE, PLANE, WORK + "/maps", WORK + "/out")
        result = {"report": report,
                  "refused": raises(surface.transfer_maps, PLANE, PLANE, WORK + "/maps",
                                    WORK + "/no", normal_format="up")}
        """)
    )
    assert "opengl or directx" in got["refused"]
    assert got["report"]["coverage"] == 1.0 and got["report"]["size"] == SIZE
    moved = cv2.imread(str(tmp_path / "out" / "T_Plane_BaseColor.png"), cv2.IMREAD_UNCHANGED)
    assert moved is not None
    np.testing.assert_array_equal(moved, image)
