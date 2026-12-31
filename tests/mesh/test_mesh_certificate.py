"""Tangent frames and the mesh certificate (phase1.5_mesh-tangents-certificate;
`docs/architecture/12-mesh-import.md` §3 Tangents, §4).

The native cases (`uzp-mesh-tests.exe run`, listed in `test_mesh_import.NATIVE_CASES`) cover the
mirrored-UV, hard-edge, coincident-opposite-faces, defect and two-island fixtures. These tests add
the certificate of every format's import report and two mesh pairs baked with the production
tangent frames: `uzp-normal-bake.exe` (`tests/mesh/normal_bake.cpp`) bakes them through `src/mesh/`
and must equal the bakes of the prototype (`src/prototype/`) code for code (CPU lane).
"""

from __future__ import annotations

import json
import math
import shutil
import subprocess
from pathlib import Path
from typing import Any

import numpy as np
import pytest

from tests.mesh.mesh_fixtures import (
    FbxGeometry,
    FbxModel,
    GltfNode,
    Primitive,
    fbx_ascii,
    gltf_document,
    write_gltf,
)
from tools.images import png
from tools.program import EXE

REPO_ROOT = Path(__file__).resolve().parents[2]
MESHES = REPO_ROOT / "tests" / "fixtures" / "meshes"
# Ray distances (file units): the frontal distance reaches every high triangle of the pair and no
# other surface lies within reach, so the hit is the analytic one.
RAY_DISTANCES = {"plane-dome": (0.5, 0.01), "hemisphere": (0.02, 0.02)}

# The triangle of every format: (0,0,0), (1,0,0), (0,1,0) facing +Z, UVs (0.1, 0.1), (0.9, 0.1),
# (0.1, 0.9) with v up: tangent +X, bitangent +Y, sign +1.
TRIANGLE = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)]
UVS_V_UP = [(0.1, 0.1), (0.9, 0.1), (0.1, 0.9)]


@pytest.fixture(scope="session")
def bake_prefix(tmp_path_factory: pytest.TempPathFactory) -> Path:
    """`zig build mesh-tests normal-prototype` into one prefix (same optimize mode for both)."""
    zig = shutil.which("zig")
    if zig is None:
        pytest.skip("zig is not on PATH; uzp-mesh-tests.exe cannot be built")
    prefix = tmp_path_factory.mktemp("uzp-mesh-bake")
    build = subprocess.run(
        [zig, "build", "mesh-tests", "normal-prototype", "--prefix", str(prefix)],
        cwd=REPO_ROOT,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=3600,
        check=False,
    )
    assert build.returncode == 0, build.stdout + build.stderr
    return prefix / "bin"


def _bakes(exe: Path, out: Path) -> dict[str, dict[str, Any]]:
    """The decoded maps, face ids and summary the executable writes for each pair, by file name."""
    bakes: dict[str, dict[str, Any]] = {}
    for pair, (height, depth) in RAY_DISTANCES.items():
        proc = subprocess.run(
            [
                *(str(exe), "--low", str(MESHES / f"{pair}-low.obj")),
                *("--high", str(MESHES / f"{pair}-high.obj"), "--size", "512"),
                *("--max-height", repr(height), "--max-depth", repr(depth)),
                *("--out-dir", str(out), "--name", pair),
            ],
            capture_output=True,
            text=True,
            timeout=600,
            check=False,
        )
        assert proc.returncode == 0, f"{exe.name} {pair}: {proc.stdout}{proc.stderr}"
        bakes[pair] = {p.name: png.read(p) for p in sorted(out.glob(f"{pair}-*.png"))}
        bakes[pair]["summary"] = json.loads((out / f"{pair}-summary.json").read_text("utf-8"))
        assert len(bakes[pair]) == 11, sorted(bakes[pair])  # world, faces, 8 tangent maps, summary
    return bakes


def _certificate(exe: Path, path: Path) -> dict[str, Any]:
    proc = subprocess.run(
        [str(exe), "import", str(path)],
        capture_output=True,
        text=True,
        encoding="utf-8",
        timeout=120,
        check=False,
    )
    assert proc.returncode == 0, proc.stdout + proc.stderr
    report: dict[str, Any] = json.loads(proc.stdout)["report"]
    assert report["certificate"]["hashes"] == report["hashes"]
    certificate: dict[str, Any] = report["certificate"]
    return certificate


def _expected_density(cm_per_unit: float) -> float:
    uv_px = 0.5 * 0.8 * 0.8 * 1024 * 1024
    surface_cm2 = 0.5 * cm_per_unit**2
    return math.sqrt(uv_px / surface_cm2)


@pytest.mark.parametrize("fmt", ["obj", "gltf", "fbx"])
def test_certificate_of_every_format(bake_prefix: Path, tmp_path: Path, fmt: str) -> None:
    """The same sound triangle passes from OBJ, glTF (v flipped at import) and FBX: no mirrored
    frame, one island, and a density in the file's units (cm for OBJ and FBX, m for glTF)."""
    if fmt == "obj":
        lines = [f"v {x} {y} {z}" for x, y, z in TRIANGLE] + [f"vt {u} {v}" for u, v in UVS_V_UP]
        path = tmp_path / "t.obj"
        path.write_text(
            "\n".join([*lines, "vn 0 0 1", "f 1/1/1 2/2/1 3/3/1", ""]), encoding="utf-8"
        )
        cm_per_unit = 1.0
    elif fmt == "gltf":
        primitive = Primitive(
            positions=TRIANGLE,
            indices=[0, 1, 2],
            normals=[(0.0, 0.0, 1.0)] * 3,
            uvs=[(u, 1.0 - v) for u, v in UVS_V_UP],  # glTF: v grows downwards
            material=0,
        )
        document, blob = gltf_document([[primitive]], [GltfNode("T", mesh=0)], ["M"], [0])
        path = write_gltf(tmp_path / "t.gltf", document, blob)
        cm_per_unit = 100.0
    else:
        geometry = FbxGeometry(
            100,
            "T",
            TRIANGLE,
            [[0, 1, 2]],
            normals=[(0.0, 0.0, 1.0)] * 3,
            uvs=UVS_V_UP,
            polygon_materials=[0],
        )
        path = tmp_path / "t.fbx"
        model = FbxModel(200, "T", 100, materials=[300])
        path.write_text(fbx_ascii([geometry], [model], {300: "M"}), encoding="utf-8")
        cm_per_unit = 1.0
    cert = _certificate(bake_prefix / f"uzp-mesh-tests{EXE}", path)
    assert cert["status"] == "pass"
    assert set(cert["corners"].values()) == {0}
    assert set(cert["faces"].values()) == {0}
    assert cert["uv"]["outside_0_1"] == 0
    (metrics,) = cert["uv"]["per_set"].values()
    assert metrics["islands"] == 1 and metrics["overlap_px"] == 0 and metrics["gap_px"] is None
    density = _expected_density(cm_per_unit)
    assert metrics["density_px_per_cm"] == pytest.approx(
        {"min": density, "p50": density, "max": density}, rel=1e-6
    )
    assert metrics["border_px"] == pytest.approx(0.1 * 1024, rel=1e-6)
    assert cert["mesh"]["triangles"] == 1 and cert["mesh"]["objects"] == 1


def test_production_frames_bake_as_the_prototype(bake_prefix: Path, tmp_path: Path) -> None:
    """Every map of both mesh pairs baked over the production importer and tangent frames equals
    the independent prototype's, code for code (CPU lane)."""
    production_dir, prototype_dir = tmp_path / "production", tmp_path / "prototype"
    production_dir.mkdir()
    prototype_dir.mkdir()
    production = _bakes(bake_prefix / f"uzp-normal-bake{EXE}", production_dir)
    prototype = _bakes(bake_prefix / f"uzp-normal-prototype{EXE}", prototype_dir)
    for pair, maps in production.items():
        assert maps.keys() == prototype[pair].keys()
        assert maps.pop("summary") == prototype[pair].pop("summary"), pair
        for name, codes in maps.items():
            assert np.array_equal(codes, prototype[pair][name]), (pair, name)
