"""The shipped presets that recording R-095 holds, through the production export on R-095's cube
(phase3.3_unreal-gltf-presets item 3.5), on the owner's machine with the private
oracle store (skipped without it).

`export-presets-legacy` and `export-presets-ocio` write the bevelled cube through Painter's PBR
Metallic Roughness and Blender presets and through the Assets3D five-map configuration, each with
the pipeline's rule (PNG 16, `infinite`, no dithering). UzPainter rebuilds the session's stack
(`test_tga_capture_replay.r322_spec`) and publishes the shipped preset with the same rule.

The files are Painter's by name. Every covered texel equals Painter's r1 and r2, except the
Normal's covered island-edge texels (EXC-014, decision 417); the uncovered texels are the padding
(EXC-013, decision 414), and the receipt names exactly those exceptions.
"""

from __future__ import annotations

import json
from pathlib import Path

import numpy as np
import pytest

from tests.evaluator.test_compositor_tile_dag import TEMPLATES_DIR
from tests.export.test_export_publication import call, consumed
from tests.export.test_tga_capture_replay import TEXTURE_SET, authored_inputs, r322_spec
from tests.export.tier0 import needs_store
from tools.parity import coverage as cov
from tools.parity.envelope.registry import current_envelope, manifest_root
from tools.parity.fit.decode import decode
from tools.parity.fit.oracle import load
from tools.parity.store.store import locate

FIVE_MAP = "assets3d-inline-five-map"
PROBE = "probe-presets-bevelled-cube-{}"
# Preset reference, the recorded configuration, and its export step in each session.
CASES = [
    ("PBR Metallic Roughness", "pbr-mr-pipeline", {"legacy": 36, "ocio": 33}),
    ("Blender (Principled BSDF)", "blender-pipeline", {"legacy": 38, "ocio": 35}),
    (FIVE_MAP, "inline-five-map-8", {"legacy": 39, "ocio": 36}),
]


@pytest.mark.parametrize("mode", ["legacy", "ocio"])
@pytest.mark.parametrize(("preset", "recorded", "steps"), CASES, ids=[c[1] for c in CASES])
def test_shipped_presets_on_r095_equal_painter(
    export_tests: Path,
    tmp_path: Path,
    preset: str,
    recorded: str,
    steps: dict[str, int],
    mode: str,
) -> None:
    needs_store()
    root = manifest_root(current_envelope()) / "tier0" / "semantics"
    golden = load(locate(), root / f"export-presets-{mode}.json")
    spec = r322_spec(golden.manifest, tmp_path / "spec")
    text = authored_inputs(golden.manifest)[PROBE.format(recorded)].read_text(encoding="utf-8")
    config = json.loads(text)
    config["exportPath"] = (tmp_path / "out").as_posix()
    if preset == FIVE_MAP:
        # The recording gives the pipeline's maps inline, under the caller's own prefix.
        config["defaultExportPreset"] = preset
        del config["exportPresets"]
    assert preset in config["defaultExportPreset"]
    (tmp_path / "spec" / "spec.json").write_text(json.dumps(spec), encoding="utf-8")
    (tmp_path / "config.json").write_text(json.dumps(config), encoding="utf-8")
    code, lines, err = call(
        export_tests,
        "publish",
        str(TEMPLATES_DIR),
        str(tmp_path / "spec" / "spec.json"),
        str(tmp_path / "config.json"),
    )
    assert code == 0 and len(lines) == 1 and "error" not in lines[0], (code, lines, err)
    selected = consumed(export_tests, tmp_path / "out")
    assert "error" not in selected, selected
    generation = tmp_path / "out" / "generations" / str(selected["generation"])
    receipt = json.loads((generation / "receipt.json").read_text(encoding="utf-8"))

    prefix = f"probe/s{steps[mode]}/"
    painter = {k.removeprefix(prefix) for k in golden.maps("r1") if k.startswith(prefix)}
    if preset == FIVE_MAP:
        painter = {name.replace("uzp_staff", TEXTURE_SET) for name in painter}
    assert painter and {f["path"] for f in receipt["files"]} == painter
    normals = {name for name in painter if "_Normal" in name}
    relied = {e["exception_id"]: set(e["paths"]) for e in receipt["exceptions_relied_on"]}
    assert relied == {"EXC-013": painter, "EXC-014": normals}, relied

    covered = cov.coverage(cov.obj_triangles(Path(spec["mesh"]), TEXTURE_SET), 256, 256)
    edge = covered & (cov.distance_bands(~covered, 1) == 1)
    for name in sorted(painter):
        ours = np.asarray(decode((generation / "files" / name).read_bytes()).values)
        compared = covered & ~edge if name in normals else covered
        theirs_name = name.replace(TEXTURE_SET, "uzp_staff") if preset == FIVE_MAP else name
        for recording in ("r1", "r2"):
            theirs = np.asarray(golden.map(recording, prefix + theirs_name).values)
            assert ours.shape == theirs.shape, (name, recording, ours.shape, theirs.shape)
            differ = int(np.count_nonzero(np.any(ours != theirs, axis=-1) & compared))
            assert differ == 0, f"{name} {recording}: {differ} compared texels differ"
