"""Tests of phase1.17_export-presets (P1-EXPORT, `docs/architecture/08-export.md` §4,
`docs/licensing-and-clean-room.md` §6; `assets/export-presets/`, `src/export/preset_aliases.h`;
decision 095).

The CPU cases run `uzp-export-tests.exe` (`presets`, `aliases`, `plan`, `export`, `receipt`) on
every lane, with the shipped presets installed beside it: the provenance record of every preset,
the alias table, the refusal of presets whose layout no recording confirms (recording R-095),
the Blender and PBR presets' layouts as R-095's admitted readbacks record them
(`export-presets-ocio` s30 and s31, `export-presets-legacy` s33 and s34), the files the Blender
preset plans (their pixels: `test_r095_production.py`),
the glTF preset's recorded layout and retained AO_Mixed refusal (R-314, decision 314),
packing, and the Assets3D five-map preset planning what the pipeline's own inline configuration
plans. The Tier 0 case reads the private oracle store and skips, saying so, on a machine without
it (decision 028): the five-map preset's normal map, written on the recorded plane goldens, is
byte-identical to Painter's files.
"""

from __future__ import annotations

import ast
import hashlib
import json
import shutil
import subprocess
from pathlib import Path
from typing import Any

import numpy as np
import pytest
from jsonschema import Draft202012Validator

from tests.export.conftest import REPO_ROOT
from tests.export.encoders_tier0 import _mesh_of, _painter_files, write_export
from tests.export.test_export_encoders import GRID, export, files_under, spec
from tests.export.test_export_plan import (
    FULL_CHANNELS,
    OCIO_CONFIG_SHA256,
    paths,
    pipeline_inline_preset,
    plan_many,
    project,
    refused,
    texture_set,
)
from tests.export.tier0 import export_spec, needs_store
from tools.parity.envelope.registry import current_envelope, manifest_root
from tools.parity.fit.oracle import load
from tools.parity.guard.guard import content_hashes, load_index, run_guard, worktree_snapshot
from tools.parity.store.store import default_root, locate

PRESETS = REPO_ROOT / "assets" / "export-presets"
SCHEMA = REPO_ROOT / "src" / "export" / "preset-provenance.schema.json"
FIVE_MAP = "assets3d-inline-five-map"
PBR = "pbr-metallic-roughness"
PBR_NAME = "PBR Metallic Roughness"
PBR_URL = f"resource://starter_assets/{PBR_NAME}"
BLENDER = "blender-principled-bsdf"
BLENDER_URL = "resource://starter_assets/Blender (Principled BSDF)"
BLENDER_VERSION = "13120355637414252359"
GLTF = "gltf-pbr-metal-roughness"
GLTF_NAME = "glTF PBR Metal Roughness"
GLTF_URL = "export-preset-generator://gltf"
# The recording an unconfirmed preset's refusal names when it is not R-095 (`parity.pending`).
PENDING_RECORDING = {
    GLTF: "R-314",
    "unreal-engine-packed": "R-322",
    "unreal-engine-packed-dds": "R-322",
}


def run(exe: Path, *args: str) -> list[dict[str, Any]]:
    proc = subprocess.run(
        [str(exe), *args],
        capture_output=True,
        text=True,
        encoding="utf-8",
        timeout=600,
        check=False,
    )
    assert proc.returncode == 0, proc.stdout + proc.stderr
    return [json.loads(line) for line in proc.stdout.splitlines() if line.strip()]


def resolve(exe: Path, directory: Path, references: list[str], tmp: Path) -> list[dict[str, Any]]:
    """`uzp-export-tests presets`: each reference resolved and its shipped preset loaded."""
    path = tmp / "references.json"
    path.write_text(json.dumps({"references": references}), encoding="utf-8")
    return run(exe, "presets", str(directory), str(path))


def preset_ids() -> list[str]:
    return sorted(
        p.name[: -len(".json")]
        for p in PRESETS.glob("*.json")
        if not p.name.endswith(".provenance.json")
    )


def shipped_config(reference: str, **extra: Any) -> dict[str, Any]:
    c: dict[str, Any] = {
        "exportPath": "C:/export",
        "defaultExportPreset": reference,
        "exportList": [{"rootPath": "s0"}],
    }
    c.update(extra)
    return c


ONE_SET = project(texture_set("s0", FULL_CHANNELS))


# ── 3.2 Provenance ───────────────────────────────────────────────────────────


def test_provenance_records_are_complete(export_tests: Path) -> None:
    """3.2: every shipped preset has a `.provenance.json` valid under its schema, naming the
    preset, one packing entry per map in the preset's order, the Painter names the alias table
    resolves to it, and parity tests that exist; an exact status names its private records."""
    [table] = run(export_tests, "aliases")
    ids = preset_ids()
    assert ids == sorted(table["shipped"])
    validator = Draft202012Validator(json.loads(SCHEMA.read_text(encoding="utf-8")))
    tests_here = {
        n.name
        for n in ast.parse(Path(__file__).read_text(encoding="utf-8")).body
        if isinstance(n, ast.FunctionDef) and n.name.startswith("test_")
    }
    for preset_id in ids:
        preset = json.loads((PRESETS / f"{preset_id}.json").read_text(encoding="utf-8"))
        record_path = PRESETS / f"{preset_id}.provenance.json"
        assert record_path.is_file(), f"{preset_id}: no provenance record"
        record = json.loads(record_path.read_text(encoding="utf-8"))
        problems = [e.message for e in validator.iter_errors(record)]
        assert problems == [], f"{preset_id}: {problems}"
        assert record["preset"] == preset["name"] == preset_id
        # "(all)" and "(material)" entries describe the preset as a whole and its .uzmat.
        maps = [e["fileName"] for e in record["packing"] if not e["fileName"].startswith("(")]
        assert maps == [m["fileName"] for m in preset["maps"]], preset_id
        aliases = sorted(name for name, target, _ in table["aliases"] if target == preset_id)
        assert sorted(record["answersTo"]) == aliases, preset_id
        parity = record["parity"]
        if parity["status"] == "exact":
            assert record["privateRecords"], f"{preset_id}: exact parity without private records"
        for test in parity["tests"]:
            path, _, name = test.partition("::")
            assert path.startswith("tests/export/test_") and path.endswith(".py"), test
            if path == "tests/export/test_export_presets.py":
                assert name in tests_here, test
            else:
                module = ast.parse((REPO_ROOT / path).read_text(encoding="utf-8")).body
                assert any(isinstance(n, ast.FunctionDef) and n.name == name for n in module), test
        if parity["layout"] == "unconfirmed":
            recording = PENDING_RECORDING.get(preset_id, "R-095")
            assert any(p["recording"] == recording for p in parity["pending"]), preset_id


def test_a_preset_without_provenance_fails_naming_it(export_tests: Path, tmp_path: Path) -> None:
    """Spec scenario "Preset without provenance": loading a preset whose record is missing fails
    naming the preset; so does a record of another preset."""
    copy = tmp_path / "presets"
    shutil.copytree(PRESETS, copy)
    (copy / f"{FIVE_MAP}.provenance.json").unlink()
    [missing] = resolve(export_tests, copy, [FIVE_MAP], tmp_path)
    assert missing["error"] == "ManifestError", missing
    assert FIVE_MAP in missing["message"] and "provenance record" in missing["message"]
    shutil.copy(
        PRESETS / "pbr-metallic-roughness.provenance.json", copy / f"{FIVE_MAP}.provenance.json"
    )
    [other] = resolve(export_tests, copy, [FIVE_MAP], tmp_path)
    assert other["error"] == "ManifestError" and "records another preset" in other["message"]


# ── 3.3 Aliases ──────────────────────────────────────────────────────────────


def test_painter_names_resolve_to_shipped_presets(export_tests: Path, tmp_path: Path) -> None:
    """3.3: Painter's preset names, and their `resource://starter_assets/` URLs without a query or
    with the recorded version, resolve to the shipped presets (UzPainter ids); an unrecorded
    version is refused naming R-095 (R-314 for the glTF preset, phase3.1 item 2.4); other text
    names no shipped preset."""
    installed = export_tests.parent / "assets" / "export-presets"
    references = [
        "Blender (Principled BSDF)",
        BLENDER_URL,
        f"{BLENDER_URL}?version={BLENDER_VERSION}",
        "PBR Metallic Roughness",
        "resource://starter_assets/PBR Metallic Roughness",
        FIVE_MAP,
        f"{BLENDER_URL}?version=1",
        "resource://starter_assets/PBR Metallic Roughness?version=1",
        "blender (principled bsdf)",
        "resource://my_shelf/Blender (Principled BSDF)",
    ]
    r = resolve(export_tests, installed, references, tmp_path)
    assert [x.get("id") for x in r[:6]] == [
        "blender-principled-bsdf",
        "blender-principled-bsdf",
        "blender-principled-bsdf",
        "pbr-metallic-roughness",
        "pbr-metallic-roughness",
        FIVE_MAP,
    ]
    assert all(x["name"] == x["id"] for x in r[:6])
    for x in r[6:8]:
        assert x["error"] == "NotYetSupported" and "R-095" in x["message"], x
    assert r[8]["id"] is None and r[9]["id"] is None
    gltf = resolve(
        export_tests, installed, [GLTF_NAME, GLTF_URL, GLTF, f"{GLTF_URL}?version=1"], tmp_path
    )
    assert [x.get("id") for x in gltf[:3]] == [GLTF] * 3
    assert gltf[3]["error"] == "NotYetSupported" and "R-314" in gltf[3]["message"], gltf[3]
    [obsolete] = resolve(
        export_tests, installed, [f"resource://starter_assets/{GLTF_NAME}"], tmp_path
    )
    assert obsolete["id"] is None

    # defaultExportPreset "Blender (Principled BSDF)" reaches the shipped preset via ParseConfig;
    # with its own parameters, which set no padding, it is refused as Painter refuses it (R-095).
    [planned] = plan_many(
        export_tests, [(ONE_SET, shipped_config("Blender (Principled BSDF)"))], tmp_path
    )
    refused(planned, "ValueError", "paddingAlgorithm is undefined")


def test_unconfirmed_presets_are_refused_naming_r095(export_tests: Path, tmp_path: Path) -> None:
    """Decision 095: a preset whose layout no recording confirms is refused before anything is
    planned, whether named by `defaultExportPreset` or by an `exportList` entry, by its Painter
    name, its URL or its id. Every shipped layout is confirmed today, so a test-only copy marks
    the PBR preset's record `unconfirmed`."""
    presets = tmp_path / "presets"
    shutil.copytree(PRESETS, presets)
    record = json.loads((presets / f"{PBR}.provenance.json").read_text(encoding="utf-8"))
    record["parity"]["layout"] = "unconfirmed"
    (presets / f"{PBR}.provenance.json").write_text(json.dumps(record), encoding="utf-8")
    cases = []
    for reference in (PBR_NAME, PBR_URL, PBR):
        entry = [{"rootPath": "s0", "exportPreset": reference}]
        for config in (shipped_config(reference), shipped_config(FIVE_MAP, exportList=entry)):
            cases.append({"project": ONE_SET, "config": config, "presets": str(presets)})
    (tmp_path / "cases.json").write_text(json.dumps(cases), encoding="utf-8")
    for result in run(export_tests, "plan", str(tmp_path / "cases.json")):
        refused(
            result,
            "NotYetSupported",
            "no recording of Painter's output confirms its layout",
            "R-095",
            "decision 095",
        )


def test_gltf_preset_refuses_unfitted_ao_mixed(export_tests: Path, tmp_path: Path) -> None:
    """Confirmed aliases reach the layout, but its packed AO_Mixed stays refused."""
    cases = []
    for reference in (GLTF_NAME, GLTF_URL, GLTF):
        parameters = [{"parameters": dict(GLTF_PARAMETERS)}]
        cases.append((ONE_SET, shipped_config(reference, exportParameters=parameters)))
        cases.append(
            (
                ONE_SET,
                shipped_config(
                    FIVE_MAP,
                    exportList=[{"rootPath": "s0", "exportPreset": reference}],
                    exportParameters=parameters,
                ),
            )
        )
    for result in plan_many(export_tests, cases, tmp_path):
        refused(result, "NotYetSupported", "AO_Mixed", "$textureSet_occlusionRoughnessMetallic")
    [unresolved] = plan_many(export_tests, [(ONE_SET, shipped_config(GLTF_URL))], tmp_path)
    refused(unresolved, "ValueError", "paddingAlgorithm is undefined")


def test_gltf_preset_plans_on_a_pilot_shaped_set(export_tests: Path, tmp_path: Path) -> None:
    """Decision 418: on a set shaped like the pilots' (OCIO with Painter's substance config, the
    default project's channels, so no AO, Emissive, Opacity or SpecularWeight channel, and a bound
    AO mesh map) the glTF preset plans: base colour RGB, the ORM with AO_Mixed in R, the normal;
    emissive and SpecularWeight are skipped as absent channels."""
    template = json.loads((REPO_ROOT / "assets/templates/default.json").read_text("utf-8"))
    channels = {c["type"]: c["format"] for c in template["channels"]}
    assert not {"AO", "Emissive", "Opacity", "SpecularWeight"} & set(channels)
    pilot = project(
        texture_set("s0", channels, mesh_maps=("AO", "Normal")),
        color_management="ocio",
        config_hash=OCIO_CONFIG_SHA256,
    )
    parameters = [{"parameters": {"paddingAlgorithm": "infinite"}}]
    [result] = plan_many(
        export_tests, [(pilot, shipped_config(GLTF_NAME, exportParameters=parameters))], tmp_path
    )
    assert "error" not in result, result
    files = {f["relativePath"]: f for f in result["plan"]["files"]}
    assert list(files) == ["s0_baseColor.png", "s0_occlusionRoughnessMetallic.png", "s0_normal.png"]
    assert packing(files["s0_occlusionRoughnessMetallic.png"])[0] == (
        "R",
        "L",
        "virtualMap",
        "AO_Mixed",
    )
    # The preset's maps 3 and 4 (emissive, SpecularWeight).
    assert {s["map"]: s["kind"] for s in result["plan"]["skipped"]} == {3: "absent", 4: "absent"}


def test_preset_references_resolve_inline_first(export_tests: Path, tmp_path: Path) -> None:
    """Decision 095: an inline preset of the referenced name wins (Painter's documented
    behaviour); an inline preset that a shipped preset's id would collide with is refused; an
    unknown name lists the inline presets, the shipped ids and the Painter names; a shelf or
    predefined preset UzPainter does not ship is NotYetSupported."""
    inline_map = {
        "fileName": "$textureSet_x",
        "channels": [
            {
                "destChannel": "L",
                "srcChannel": "L",
                "srcMapType": "documentMap",
                "srcMapName": "height",
            }
        ],
        "parameters": {
            "fileFormat": "png",
            "bitDepth": "16",
            "dithering": False,
            "paddingAlgorithm": "infinite",
        },
    }
    cases = [
        (
            ONE_SET,
            shipped_config(
                "Blender (Principled BSDF)",
                exportPresets=[{"name": "Blender (Principled BSDF)", "maps": [inline_map]}],
            ),
        ),
        (
            ONE_SET,
            shipped_config(
                "PBR Metallic Roughness",
                exportPresets=[{"name": "pbr-metallic-roughness", "maps": [inline_map]}],
            ),
        ),
        (ONE_SET, shipped_config("Blender")),
        (ONE_SET, shipped_config("resource://my_shelf/Mine")),
        (ONE_SET, shipped_config("export-preset-generator://unshipped")),
    ]
    r = plan_many(export_tests, cases, tmp_path)
    assert [f["relativePath"] for f in r[0]["plan"]["files"]] == ["s0_x.png"]
    refused(r[1], "ValueError", "an inline preset of that name would shadow")
    message = refused(r[2], "ValueError", 'unknown export preset "Blender"')
    assert "Blender (Principled BSDF)" in message and FIVE_MAP in message
    for x in r[3:]:
        refused(x, "NotYetSupported", "UzPainter does not ship", "decision 095")


# ── The glTF preset (phase3.1_unreal-gltf-pbr-preset, decision 314) ──────────

GLTF_CHANNELS = {
    "BaseColor": "sRGB8",
    "SpecularRoughness": "L8",
    "BaseMetalness": "L8",
    "Height": "L16F",
    "Normal": "RGB16F",
    "AO": "L16",
    "Emissive": "sRGB8",
    "SpecularWeight": "L8",
}
GLTF_PARAMETERS = {"bitDepth": "16", "paddingAlgorithm": "infinite", "dithering": False}
NO_OCCLUSION = [
    "$textureSet_baseColor",
    "$textureSet_normal",
    "$textureSet_emissive",
    "$textureSet_SpecularWeight",
]


def gltf_inline(*output_maps: str) -> dict[str, Any]:
    """The authored glTF maps as an inline preset, optionally filtered to supported outputs."""
    preset = json.loads((PRESETS / f"{GLTF}.json").read_text(encoding="utf-8"))
    preset["name"] = "gltf-copy"
    entry: dict[str, Any] = {"rootPath": "s0"}
    if output_maps:
        entry["filter"] = {"outputMaps": list(output_maps)}
    return {
        "exportPath": "C:/export",
        "defaultExportPreset": "gltf-copy",
        "exportPresets": [preset],
        "exportList": [entry],
        "exportParameters": [{"parameters": dict(GLTF_PARAMETERS)}],
    }


def packing(file: dict[str, Any]) -> list[tuple[str, str, str, str]]:
    return [
        (c["destChannel"], c["srcChannel"], c["source"]["srcMapType"], c["source"]["srcMapName"])
        for c in file["channels"]
    ]


def test_gltf_preset_packs_the_gltf_slots(export_tests: Path, tmp_path: Path) -> None:
    """2.2, 2.5 (decision 314): the glTF preset's maps plan as the glTF 2.0 metallic-roughness
    material binds them: base colour RGB (A from opacity, dropped without an opacity channel),
    occlusion R, roughness G and metalness B in one map, the OpenGL (+Y up) normal and
    emissive RGB, each a PNG; the occlusion map reads AO_Mixed, planned on a set with an L16 AO
    channel and an AO mesh map (decision 411); SpecularWeight, which has no glTF core slot, is its
    own file, and the receipt
    reports it as a consumer gap (decision 023); Height has no map."""
    one_set = project(texture_set("s0", GLTF_CHANNELS, mesh_maps=("AO",)))
    with_opacity = project(texture_set("s0", {**GLTF_CHANNELS, "Opacity": "L8"}))
    planned, occlusion, alpha = plan_many(
        export_tests,
        [
            (one_set, gltf_inline(*NO_OCCLUSION)),
            (one_set, gltf_inline()),
            (with_opacity, gltf_inline("$textureSet_baseColor")),
        ],
        tmp_path,
    )
    files = {f["relativePath"]: f for f in planned["plan"]["files"]}
    assert list(files) == [
        "s0_baseColor.png",
        "s0_normal.png",
        "s0_emissive.png",
        "s0_SpecularWeight.png",
    ]
    assert all(f["parameters"]["fileFormat"] == "png" for f in files.values())
    assert packing(files["s0_baseColor.png"]) == [(c, c, "documentMap", "basecolor") for c in "RGB"]
    preset = json.loads((PRESETS / f"{GLTF}.json").read_text(encoding="utf-8"))
    orm = preset["maps"][1]
    assert orm["fileName"] == "$textureSet_occlusionRoughnessMetallic"
    assert [(c["destChannel"], c["srcMapType"], c["srcMapName"]) for c in orm["channels"]] == [
        ("R", "virtualMap", "AO_Mixed"),
        ("G", "documentMap", "roughness"),
        ("B", "documentMap", "metallic"),
    ]
    assert all(f["parameters"]["bitDepth"] == "16" for f in files.values())
    assert all(not f["parameters"]["dithering"] for f in files.values())
    assert packing(files["s0_normal.png"]) == [(c, c, "virtualMap", "Normal_OpenGL") for c in "RGB"]
    assert packing(files["s0_emissive.png"]) == [(c, c, "documentMap", "emissive") for c in "RGB"]
    assert packing(files["s0_SpecularWeight.png"]) == [("L", "L", "documentMap", "specularweight")]
    orm_file = {f["relativePath"]: f for f in occlusion["plan"]["files"]}[
        "s0_occlusionRoughnessMetallic.png"
    ]
    assert packing(orm_file) == [
        ("R", "L", "virtualMap", "AO_Mixed"),
        ("G", "L", "documentMap", "roughness"),
        ("B", "L", "documentMap", "metallic"),
    ]
    [base] = alpha["plan"]["files"]
    assert base["layout"] == "RGBA" and packing(base)[3] == ("A", "L", "documentMap", "opacity")
    own = gltf_inline(*NO_OCCLUSION)
    own["exportParameters"] = [{"parameters": {"paddingAlgorithm": "infinite"}}]
    [defaults] = plan_many(export_tests, [(one_set, own)], tmp_path)
    assert all(f["parameters"]["bitDepth"] == "8" for f in defaults["plan"]["files"])
    assert [f["parameters"]["dithering"] for f in defaults["plan"]["files"]] == [
        False,
        True,
        False,
        False,
    ]

    (tmp_path / "project.json").write_text(json.dumps(one_set), encoding="utf-8")
    (tmp_path / "config.json").write_text(
        json.dumps(gltf_inline("$textureSet_SpecularWeight")), encoding="utf-8"
    )
    [receipt] = run(
        export_tests, "receipt", str(tmp_path / "project.json"), str(tmp_path / "config.json")
    )
    [spec_file] = receipt["files"]
    assert spec_file["path"] == "s0_SpecularWeight.png"
    [gap] = spec_file["consumer_gaps"]
    assert gap["channel"] == "SpecularWeight" and "not applied by the export" in gap["gap"]


@pytest.mark.parametrize("suffix,depth", [("predefined", 16), ("predefined-padding", 8)])
def test_gltf_layout_matches_private_r314_and_pipeline_repeats(suffix: str, depth: int) -> None:
    """R-314 confirms layout; this does not claim UzPainter/Painter pixel parity."""
    needs_store()
    preset = json.loads((PRESETS / f"{GLTF}.json").read_text(encoding="utf-8"))
    for mode in ("legacy", "ocio"):
        golden = load(
            locate(),
            manifest_root(current_envelope())
            / f"tier0/semantics/export-presets-gltf-{suffix}-{mode}.json",
        )
        for recording in golden.recordings.values():
            [capture] = [
                output
                for output in recording.outputs.values()
                if output.get("call", "").endswith("PredefinedExportPreset.list_output_maps")
            ]
            observed = capture["value"][GLTF_NAME]
            assert observed["url"] == GLTF_URL
            assert len(observed["output_maps"]) == 4
            for authored, oracle in zip(preset["maps"][:4], observed["output_maps"], strict=True):
                assert oracle["fileName"] == authored["fileName"].replace(
                    "$textureSet", "uzp_bevelled_cube"
                )
                assert oracle["parameters"] == authored["parameters"]
                normalized = [
                    {**channel, "srcMapName": channel["srcMapName"].lower()}
                    for channel in oracle["channels"]
                ]
                expected = [
                    {**channel, "srcMapName": channel["srcMapName"].lower()}
                    for channel in authored["channels"]
                ]
                assert normalized == expected
            maps = golden.maps(recording.recording_id)
            assert len(maps) == 4
            for output_id in maps:
                assert (
                    golden.output(recording.recording_id, output_id)["storage_format"][
                        "bits_per_channel"
                    ]
                    == depth
                )
                assert golden.map_sha256("r1", output_id) == golden.map_sha256("r2", output_id)


# ── The Blender preset (R-095: `export-presets-ocio` s31, `export-presets-legacy` s34) ───────

# Each map as R-095's readbacks list it: its name, its sources ("RGB": R, G, B from R, G, B; "L":
# R, G, B each from L), the map it reads and its PNG bit depth; no dithering, no padding.
BLENDER_LAYOUT = [
    ("BaseColor", "RGB", "documentMap", "baseColor", "8"),
    ("Normal", "RGB", "virtualMap", "Normal_OpenGL", "16"),
    ("Metallic", "L", "documentMap", "metallic", "8"),
    ("Roughness", "L", "documentMap", "roughness", "8"),
    ("Emission", "RGB", "documentMap", "emissive", "8"),
    ("Alpha", "L", "documentMap", "opacity", "8"),
    ("Displacement", "L", "documentMap", "height", "8"),
]
BLENDER_RECORDS = {
    "18ca9d7dbf8a82ab3a74ce79cf76c82547d3bcce5267115aea5075dab825dbc0",  # ocio, 12.2.0
    "9e84c5d35661be308385a64d74be8b9003f038a975d744f1e138ff95ff6d3aec",  # ocio, 12.1.5
    "4970d2b0c3619fba4bdca9538a8e04659c2c6d0c3256ad129185d7c245a98d98",  # legacy, 12.2.0
    "59ef801eaf67c74879e3f5ec51dc526da110ce80fc364c4e366f2ba2582701bf",  # tunic-v10
}
# The stack of the R-095 cube under OCIO and of the Tunic; the Legacy cube adds two channels.
FIVE_CHANNELS = {
    "BaseColor": "sRGB8",
    "BaseMetalness": "L8",
    "Height": "L16F",
    "Normal": "RGB16F",
    "SpecularRoughness": "L8",
}
SEVEN_CHANNELS = {**FIVE_CHANNELS, "EmissionColor": "sRGB8", "Opacity": "L8"}
CUBE = "uzp_bevelled_cube"
# The files Painter wrote through the pipeline's PNG 16 infinite rule (R6/R7 `blender-pipeline`):
# OCIO step 35 and Legacy step 38; and the Tunic's (configuration 7167a93e, export step 2).
OCIO_FILES = [
    f"{CUBE}_{m}.png"
    for m in ("BaseColor_sRGB", "Normal_Raw", "Metallic_Raw", "Roughness_Raw", "Displacement_Raw")
]
LEGACY_FILES = [f"{CUBE}_{m[0]}.png" for m in BLENDER_LAYOUT]
TUNIC_FILES = [
    "DefaultMaterial_BaseColor_sRGB.png",
    "DefaultMaterial_Normal_Raw.png",
    "DefaultMaterial_Metallic_Raw.png",
    "DefaultMaterial_Roughness_Raw.png",
    "DefaultMaterial_Displacement_Raw.png",
]
TUNIC_CONFIG = REPO_ROOT / "parity" / "fixtures" / "tier1" / "tunic-v10" / "export-config.json"
PROBE = "probe-presets-bevelled-cube-blender-{}"


def blender_map(label: str, sources: str, kind: str, name: str, depth: str) -> dict[str, Any]:
    return {
        "fileName": f"$textureSet_{label}(_$colorSpace)(.$udim)",
        "channels": [
            {
                "destChannel": c,
                "srcChannel": c if sources == "RGB" else "L",
                "srcMapType": kind,
                "srcMapName": name,
            }
            for c in "RGB"
        ],
        "parameters": {"fileFormat": "png", "bitDepth": depth, "dithering": False},
    }


def blender_packing(label: str) -> list[tuple[str, str, str, str]]:
    [(_, sources, kind, name, _)] = [m for m in BLENDER_LAYOUT if m[0] == label]
    return [(c, c if sources == "RGB" else "L", kind, name) for c in "RGB"]


def test_blender_preset_is_painters_layout(export_tests: Path, tmp_path: Path) -> None:
    """R-095 (decision 095): the shipped Blender preset is, map for map and field for field, the
    layout Painter's readbacks list: seven maps named with `(.$udim)`; Metallic, Roughness, Alpha
    and Displacement RGB from L; PNG without dithering, Normal 16-bit and the others 8-bit; no
    padding. Its layout is confirmed, so it loads by its Painter name, URL and id."""
    preset = json.loads((PRESETS / f"{BLENDER}.json").read_text(encoding="utf-8"))
    assert preset == {"name": BLENDER, "maps": [blender_map(*m) for m in BLENDER_LAYOUT]}
    installed = export_tests.parent / "assets" / "export-presets"
    references = ["Blender (Principled BSDF)", BLENDER_URL, BLENDER]
    for x in resolve(export_tests, installed, references, tmp_path):
        assert x["id"] == x["name"] == BLENDER and x["layout"] == "confirmed", x
        assert x["pending"] == ["R-095"] and x["maps"] == [m["fileName"] for m in preset["maps"]]
    record = json.loads((PRESETS / f"{BLENDER}.provenance.json").read_text(encoding="utf-8"))
    assert {r["record_sha256"] for r in record["privateRecords"]} == BLENDER_RECORDS
    assert all(p["status"] == "confirmed" for p in record["packing"])
    assert record["parity"]["layout"] == "confirmed" and record["parity"]["status"] == "pending"


def test_blender_preset_plans_painters_files(export_tests: Path, tmp_path: Path) -> None:
    """R-095 R6/R7 and the Tunic (decisions 095 and 190): through the pipeline's PNG 16 infinite
    rule the Blender preset plans, by name and in order, the files Painter wrote: five under OCIO,
    on the cube's stack and on the Tunic (its real configuration 7167a93e, given an export path),
    the absent Emission and Alpha omitted; seven under Legacy. With its own parameters and a
    padding rule each map keeps its PNG depth, without dithering; with its own parameters alone
    it is refused, as Painter refuses it (s34, s37: no padding). Under OCIO, `$colorSpace` of an
    sRGB8 Emission is `sRGB`, as Painter lists `_Emission_sRGB` (decision 422)."""
    assert hashlib.sha256(TUNIC_CONFIG.read_bytes()).hexdigest().startswith("7167a93e")
    tunic = json.loads(TUNIC_CONFIG.read_text(encoding="utf-8"))
    tunic["exportPath"] = "C:/export"
    ocio = {"color_management": "ocio", "config_hash": OCIO_CONFIG_SHA256}
    tunic_set = project(
        texture_set("DefaultMaterial", FIVE_CHANNELS, resolution=(4096, 4096)), **ocio
    )
    five = project(texture_set(CUBE, FIVE_CHANNELS), **ocio)
    seven = project(texture_set(CUBE, SEVEN_CHANNELS))
    seven_ocio = project(texture_set(CUBE, SEVEN_CHANNELS), **ocio)
    rule = {"fileFormat": "png", "bitDepth": "16", "paddingAlgorithm": "infinite"}
    pipeline = [{"parameters": {**rule, "dithering": False}}]
    padding = [{"parameters": {"paddingAlgorithm": "infinite"}}]
    cube = [{"rootPath": CUBE}]
    r = plan_many(
        export_tests,
        [
            (tunic_set, tunic),
            (five, shipped_config(BLENDER_URL, exportList=cube, exportParameters=pipeline)),
            (seven, shipped_config(BLENDER_URL, exportList=cube, exportParameters=pipeline)),
            (seven, shipped_config(BLENDER_URL, exportList=cube, exportParameters=padding)),
            (seven, shipped_config(BLENDER_URL, exportList=cube)),
            (five, shipped_config(BLENDER_URL, exportList=cube)),
            (seven_ocio, shipped_config(BLENDER_URL, exportList=cube, exportParameters=pipeline)),
        ],
        tmp_path,
    )
    assert paths(r[0]) == TUNIC_FILES
    assert paths(r[1]) == OCIO_FILES
    assert paths(r[2]) == LEGACY_FILES
    for result in r[:3]:
        for f in result["plan"]["files"]:
            label = f["fileName"].removeprefix("$textureSet_").partition("(")[0]
            assert f["layout"] == "RGB" and packing(f) == blender_packing(label), f
            assert {k: f["parameters"][k] for k in (*rule, "dithering")} == pipeline[0][
                "parameters"
            ], f
    assert {f["parameters"]["sizeLog2"] for f in r[0]["plan"]["files"]} == {12}
    assert paths(r[3]) == LEGACY_FILES
    assert [f["parameters"]["bitDepth"] for f in r[3]["plan"]["files"]] == [
        m[4] for m in BLENDER_LAYOUT
    ]
    assert not any(f["parameters"]["dithering"] for f in r[3]["plan"]["files"])
    for result in r[4:6]:
        refused(result, "ValueError", "paddingAlgorithm is undefined")
    # Decision 422 (R-322's `Emissive_sRGB`): an sRGB8 EmissionColor's RGB is `sRGB` under OCIO,
    # the `_Emission_sRGB` Painter lists.
    assert f"{CUBE}_Emission_sRGB.png" in paths(r[6])


def test_pbr_layout_matches_private_r095_readback(export_tests: Path, tmp_path: Path) -> None:
    """R-095 confirms the PBR preset: in r1 and r2 of both sessions Painter's readback
    (`export-presets-ocio` s30, `export-presets-legacy` s33) is the shipped preset, six maps named
    `$mesh_$textureSet_<Map>(_$colorSpace)(.$udim)`, and its own parameters raise for want of a
    padding algorithm. It loads as confirmed by its Painter name, URL and id."""
    installed = export_tests.parent / "assets" / "export-presets"
    preset = json.loads((PRESETS / f"{PBR}.json").read_text(encoding="utf-8"))
    for x in resolve(export_tests, installed, [PBR_NAME, PBR_URL, PBR], tmp_path):
        assert x["id"] == PBR and x["layout"] == "confirmed" and x["pending"] == ["R-095"], x
        assert x["maps"] == [m["fileName"] for m in preset["maps"]]
    needs_store()
    record = json.loads((PRESETS / f"{PBR}.provenance.json").read_text(encoding="utf-8"))
    cited = {r["record_sha256"] for r in record["privateRecords"]}
    root = manifest_root(current_envelope()) / "tier0" / "semantics"
    for name in ("export-presets-ocio", "export-presets-legacy"):
        golden = load(locate(), root / f"{name}.json")
        assert golden.record_sha256 in cited
        for recording in golden.recordings.values():
            [layout] = [
                o
                for o in recording.outputs.values()
                if o.get("call", "").endswith("ResourceExportPreset.list_output_maps")
                and o["args"].get("preset") == PBR_URL
            ]
            assert layout["value"] == preset["maps"], name
            [own] = [
                o
                for o in recording.outputs.values()
                if o.get("args", {}).get("config") == "probe-presets-bevelled-cube-pbr-mr-own"
            ]
            assert own["raised"]["type"] == "ValueError"
            assert "padding algorithm could not be resolved" in own["raised"]["message"]


def test_blender_layout_matches_private_r095_readback() -> None:
    """R-095 confirms the layout, the names and the channel counts; this does not claim pixel
    parity. In r1 and r2 of `export-presets-ocio` and `export-presets-legacy`, Painter's readback
    of the Blender preset is the shipped preset exactly; its own parameters raise for want of a
    padding algorithm; the pipeline rule writes the files `test_blender_preset_plans_painters_files`
    plans, each RGB at 16 bits. The Tunic's files are the five it plans, each RGB. Each record is
    one the provenance cites."""
    needs_store()
    preset = json.loads((PRESETS / f"{BLENDER}.json").read_text(encoding="utf-8"))
    root = manifest_root(current_envelope())

    def one(outputs: list[dict[str, Any]], call: str, key: str, value: str) -> dict[str, Any]:
        [found] = [
            o
            for o in outputs
            if o.get("call", "").endswith(call) and o.get("args", {}).get(key) == value
        ]
        return found

    for name, files in (
        ("export-presets-ocio", OCIO_FILES),
        ("export-presets-legacy", LEGACY_FILES),
    ):
        golden = load(locate(), root / "tier0" / "semantics" / f"{name}.json")
        assert golden.record_sha256 in BLENDER_RECORDS
        assert set(golden.recordings) == {"r1", "r2"}
        for recording in golden.recordings.values():
            outputs = list(recording.outputs.values())
            layout = one(outputs, "ResourceExportPreset.list_output_maps", "preset", BLENDER_URL)
            assert layout["value"] == preset["maps"], name
            own = one(outputs, "export.list_project_textures", "config", PROBE.format("own"))
            assert own["raised"]["type"] == "ValueError"
            assert "padding algorithm could not be resolved" in own["raised"]["message"]
            written = one(
                outputs, "export.export_project_textures", "config", PROBE.format("pipeline")
            )
            assert written["value"]["textures"] == {CUBE: files}, name
            step = written["output_id"].removesuffix("export")
            maps = {
                o["map"]: o["storage_format"]
                for o in outputs
                if o["kind"] == "exported_map" and o["output_id"].startswith(step)
            }
            assert sorted(maps) == sorted(files), name
            assert all(s["channels"] == 3 and s["bits_per_channel"] == 16 for s in maps.values())
    tunic = load(locate(), root / "phase2" / "tier1" / "tunic-v10.json")
    assert tunic.record_sha256 in BLENDER_RECORDS
    for recording in tunic.recordings.values():
        maps = {
            o["map"]: o["storage_format"]
            for o in recording.outputs.values()
            if o["kind"] == "exported_map"
        }
        assert sorted(maps) == sorted(f.removesuffix(".png") for f in TUNIC_FILES)
        assert all(s["channels"] == 3 for s in maps.values())


# ── The Assets3D five-map preset ─────────────────────────────────────────────


def strip_preset(plan: dict[str, Any]) -> list[dict[str, Any]]:
    return [{k: v for k, v in f.items() if k not in ("preset", "path")} for f in plan["files"]]


def test_five_map_preset_plans_the_pipeline_maps(export_tests: Path, tmp_path: Path) -> None:
    """2.1, 4.1: the shipped five-map preset plans, file for file (names, channels, sources,
    parameters), what the pipeline's inline configuration (`painter_export.py`, its prefix the
    texture set's name and its sizeLog2 the set's size) plans; the hat v8 SpecularWeight map is
    not in it."""
    pipeline = pipeline_inline_preset("$textureSet", False)
    pipeline["exportList"] = [{"rootPath": "s0"}]
    pipeline["exportParameters"][0]["parameters"].pop("sizeLog2")
    shipped = shipped_config(FIVE_MAP, exportPath=pipeline["exportPath"])
    theirs, ours = plan_many(export_tests, [(ONE_SET, pipeline), (ONE_SET, shipped)], tmp_path)
    assert [f["relativePath"] for f in ours["plan"]["files"]] == [
        "s0_BaseColor.png",
        "s0_Roughness.png",
        "s0_Metallic.png",
        "s0_Height.png",
        "s0_Normal.png",
    ]
    assert strip_preset(ours["plan"]) == strip_preset(theirs["plan"])
    assert ours["list"] == theirs["list"]
    assert {f["preset"] for f in ours["plan"]["files"]} == {FIVE_MAP}


def test_five_map_preset_writes_basecolor_srgb_encoded(export_tests: Path, tmp_path: Path) -> None:
    """Decision 126: an export through the five-map preset writes BaseColor (sRGB8) as the PNG 16
    write of the sRGB encode of its linear read-out, beside the other maps the stack has."""
    from tests.export.tier0 import evaluate_files, srgb16
    from tools.parity.fit.decode import decode

    spec_path = spec(tmp_path / "spec", GRID)
    out = tmp_path / "out"
    cfg = shipped_config(FIVE_MAP, exportPath=out.as_posix())
    result = export(export_tests, spec_path, cfg, tmp_path / "run")
    assert "error" not in result, result
    written = files_under(out)
    assert "s0_BaseColor.png" in written and "s0_Normal.png" in written, sorted(written)
    document = json.loads(spec_path.read_text(encoding="utf-8"))
    rasters = evaluate_files(export_tests, document, cfg, tmp_path / "spec")
    linear = rasters["s0_BaseColor.png"]
    assert np.array_equal(decode(written["s0_BaseColor.png"]).values, srgb16(linear))


# ── Tier 0 (owner's machine) ─────────────────────────────────────────────────

PLANE_GOLDEN = "semantics/height-normal-plane-amplitudes"


def test_five_map_preset_normal_equals_painter_files(export_tests: Path, tmp_path: Path) -> None:
    """3.1 (the part the current envelope records): the five-map preset's Normal map, written by
    WriteExport on the rebuilt plane goldens (s0-s3), is byte-identical to the Normal_OpenGL PNG 16
    file Painter exported (r1, and r2 where it equals r1, decision 032). The preset's other maps
    have no Painter record on a UzmiGames fixture yet (recording R-095)."""
    needs_store()
    golden = load(locate(), manifest_root(current_envelope()) / "tier0" / f"{PLANE_GOLDEN}.json")
    manifest = golden.manifest
    [step] = [
        s["step"]
        for s in manifest["instruction_sequence"]["steps"]
        if s["call"].endswith("export_project_textures")
        and "virtualMap/Normal_OpenGL:RGB" in s["args"]["maps"]
        and s["args"].get("file_format", "png") == "png"
    ]
    compared = 0
    for texture_set_name in ("s0", "s1", "s2", "s3"):
        workdir = tmp_path / texture_set_name
        built = export_spec(manifest, texture_set_name, workdir / "spec")
        built["mesh"] = str(_mesh_of(manifest))
        out = workdir / "out"
        config = shipped_config(
            FIVE_MAP,
            exportPath=out.as_posix(),
            exportList=[
                {"rootPath": texture_set_name, "filter": {"outputMaps": ["$textureSet_Normal"]}}
            ],
        )
        result = write_export(export_tests, built, workdir / "spec", config, workdir / "run")
        assert "error" not in result, result
        [written] = result["written"]
        assert written["relativePath"] == f"{texture_set_name}_Normal.png"
        r1 = _painter_files(golden, "r1", step, texture_set_name)
        painter_name = f"{texture_set_name}_Normal_OpenGL.png"
        assert written["sha256"] == r1[painter_name], f"{texture_set_name}: differs from r1"
        r2 = _painter_files(golden, "r2", step, texture_set_name).get(painter_name)
        if r2 == r1[painter_name]:
            assert written["sha256"] == r2
        compared += 1
    assert compared == 4


# ── 3.4 Guard ────────────────────────────────────────────────────────────────


def test_shipped_presets_pass_the_guard() -> None:
    """3.4: no shipped preset file or record holds a private oracle record, and none matches a
    private-store hash (the repository guard of P0-STORE, with the owner's store index where it
    exists); the guard does see these files: an index holding a preset's hash blocks it."""
    snapshot = worktree_snapshot(REPO_ROOT, ["assets/export-presets/"])
    assert sorted(snapshot.checked) == sorted(
        f"assets/export-presets/{p.name}" for p in PRESETS.iterdir()
    )
    root = default_root()
    index_path = root / "index.json" if root is not None else None
    index = load_index(index_path) if index_path is not None and index_path.is_file() else None
    assert run_guard(REPO_ROOT, snapshot, index) == []
    planted = frozenset(content_hashes((PRESETS / f"{FIVE_MAP}.json").read_bytes()))
    findings = run_guard(REPO_ROOT, snapshot, planted)
    assert [(f.path, f.rule) for f in findings] == [
        (f"assets/export-presets/{FIVE_MAP}.json", "store-hash")
    ]
    if index is None:
        pytest.skip(
            "no private store index on this machine: the store-hash rule ran on a planted "
            "index only (hosted CI, decision 028)"
        )
