"""`uzpainter_native.resource.toned_image` (`src/python/material_tone.h`): an image with another
average and its own detail. CPU only, no project."""

from __future__ import annotations

from pathlib import Path
from typing import Any

import cv2
import numpy as np
import numpy.typing as npt

from tests.python.conftest import Run
from tests.python.test_pyapi_native import ok


def linear(x: npt.NDArray[Any]) -> npt.NDArray[np.float64]:
    return np.where(x <= 0.04045, x / 12.92, ((x + 0.055) / 1.055) ** 2.4)


def test_an_image_takes_an_average_and_keeps_its_detail(run: Run, tmp_path: Path) -> None:
    random = np.random.default_rng(3)
    colour = random.integers(40, 160, (48, 64, 3), np.uint8)
    rough = random.integers(100, 140, (48, 64), np.uint8)
    cut = np.dstack([colour, random.integers(0, 256, (48, 64), np.uint8)])
    for name, values in (("c", colour), ("r", rough), ("a", cut)):
        assert cv2.imwrite(str(tmp_path / f"{name}.png"), values)
    got = ok(
        run("""
        from uzpainter_native import resource
        def tone(name, out, **how):
            resource.toned_image(f"{WORK}/{name}.png", f"{WORK}/{out}.png", **how)
        tone("c", "c1", color=[0.3, 0.4, 0.5])
        tone("c", "c2", color=(0.3, 0.4, 0.5), detail=0)
        tone("a", "a1", color=[0.3, 0.4, 0.5])
        tone("r", "r1", value=0.3)
        tone("r", "r2", value=0.3, detail=2)
        result = {"neither": raises(tone, "c", "no"),
                  "both": raises(tone, "c", "no", color=[0, 0, 0], value=0.5),
                  "range": raises(tone, "c", "no", color=[0, 0, 255]),
                  "missing": raises(tone, "none", "no", value=0.5),
                  "written": os.path.exists(WORK + "/no.png")}
        """)
    )
    assert got["neither"].startswith("ValueError: ") and got["both"].startswith("ValueError: ")
    assert "from 0 to 1" in got["range"] and "none.png" in got["missing"]
    assert got["written"] is False

    def read(name: str) -> npt.NDArray[np.float64]:
        image = cv2.imread(str(tmp_path / f"{name}.png"), cv2.IMREAD_UNCHANGED)
        assert image is not None and image.dtype == np.uint16
        return np.asarray(image / 65535.0)

    wanted = linear(np.array([0.5, 0.4, 0.3]))  # OpenCV reads blue first
    source = linear(colour / 255.0)
    toned = linear(read("c1"))
    np.testing.assert_allclose(toned.mean((0, 1)), wanted, rtol=1e-3)
    np.testing.assert_allclose(toned / wanted, source / source.mean((0, 1)), rtol=2e-3)
    np.testing.assert_allclose(linear(read("c2")), np.broadcast_to(wanted, source.shape), rtol=1e-3)
    np.testing.assert_allclose(read("a1")[..., :3], read("c1"), atol=2e-5)
    np.testing.assert_allclose(read("a1")[..., 3], cut[..., 3] / 255.0, atol=2e-5)
    away = rough / 255.0 - (rough / 255.0).mean()
    np.testing.assert_allclose(read("r1"), 0.3 + away, atol=2e-5)
    np.testing.assert_allclose(read("r2"), 0.3 + 2 * away, atol=2e-5)
