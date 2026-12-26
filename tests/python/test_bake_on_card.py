"""The rays of a production bake on the graphics card (`src/bake/gpu_rays.h`) against the ones the
processor casts: the same creature baked both ways by `UzPainter.exe run`.

The backend chooses the way: on Windows DirectX casts on the card, Vulkan has no caster and leaves
the rays to the processor; on Linux Vulkan casts, and without DirectX the processor does. The card
works in single precision, so the maps agree to a small distance, not to the byte."""

from __future__ import annotations

import json
import os
import subprocess
from pathlib import Path
from typing import Any

import numpy as np
import pytest

from tests.python.conftest import FACADE_PRELUDE, JSON_PREFIX
from tests.python.test_production_bake import BAKE, creature
from tests.python.test_production_profile import pixels
from tests.python.test_pyapi_cli import painter  # noqa: F401

CARD, PROCESSOR = ("dx12", "vulkan") if os.name == "nt" else ("vulkan", "dx12")
NAMES = {
    "normal_base": "RGB",
    "ambient_occlusion": "L",
    "id": "RGB",
    "world_space_normals": "RGB",
    "position": "RGB",
    "curvature": "L",
    "thickness": "L",
}
SCRIPT = """
production(mesh=WORK + "/low.fbx")
t = ts.all_texture_sets()[0]
p = centimetres(t)
c = p.common()
p.set({c["SubSampling"]: c["SubSampling"].enum_value(SAMPLES),
       c["IgnoreBackface"]: SAMPLES != "None"})
report = bake(t)
result = {"status": report["status"]}
for n, letters in NAMES.items():
    write(OUT + "/" + n, "meshMap", n, letters, "passthrough")
project.save_as(WORK + "/" + OUT + ".uzp")
"""


def bake(painter: Path, folder: Path, backend: str, samples: str) -> dict[str, Any]:  # noqa: F811
    out = f"{backend}-{samples}"
    script = folder / f"{out}.py"
    given = f"\nOUT, SAMPLES, NAMES = {out!r}, {samples!r}, {NAMES!r}\n"
    script.write_text(FACADE_PRELUDE + BAKE + given + SCRIPT, encoding="utf-8")
    process = subprocess.run(
        [str(painter), "run", str(script), str(folder), "--gpu-backend", backend],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=300,
        check=False,
    )
    lines = [line for line in process.stdout.splitlines() if line.startswith(JSON_PREFIX)]
    assert process.returncode == 0 and lines, process.stdout + process.stderr
    assert json.loads(lines[-1][len(JSON_PREFIX) :])["result"]["status"] == "Success"
    maps = {name: pixels(folder / out / name / "map.png").astype(int) for name in NAMES}
    process = subprocess.run(
        [str(painter), "inspect", str(folder / f"{out}.uzp"), "--recipe"],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=60,
        check=True,
    )
    return {"maps": maps, "recipe": process.stdout}


@pytest.mark.skipif(os.environ.get("UZP_NO_GPU") == "1", reason="casts rays on the graphics card")
@pytest.mark.parametrize("samples", ["None", "Subsampling 2x2"])
def test_the_card_bakes_what_the_processor_bakes(
    painter: Path,  # noqa: F811
    tmp_path: Path,
    samples: str,
) -> None:
    creature(tmp_path, 0.01)
    card = bake(painter, tmp_path, CARD, samples)
    processor = bake(painter, tmp_path, PROCESSOR, samples)
    assert f'"{CARD}_rt"' in card["recipe"] and '"embree"' not in card["recipe"]
    assert '"embree"' in processor["recipe"] and '_rt"' not in processor["recipe"]
    for name, expected in processor["maps"].items():
        apart = np.abs(card["maps"][name] - expected)
        # A ray along an edge may fall on the other side of it: single texels, never an area.
        assert (apart > 2).mean() < 0.002, (name, apart.max(), (apart > 2).mean())
        assert apart.mean() < 0.05, (name, apart.mean())
