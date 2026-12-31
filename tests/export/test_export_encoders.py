"""Tests of phase1.16_export-processing-encoders (P1-EXPORT, `docs/architecture/08-export.md` §3,
§5; `src/export/encode.h`, `padding.h`, `png_writer.h`, `exr_writer.h`, `write.h`; decisions 089
and 090).

The CPU cases run `uzp-export-tests.exe` (`roundtrip`, `export`) on every lane: encoder round
trips and byte determinism across processes, the dry run against the files `WriteExport` writes,
and the refusals of every processing no recording covers (recording R-090). The Tier 0 cases read
the private oracle store and skip, saying so, on a machine without it (hosted CI, decision 028);
the local run on the owner's machine (`parity/reports/phase1/export-processing-encoders.md`) is
their evidence:

- every PNG and OpenEXR file the reference program exported in the current envelope, decoded and
  encoded again by UzPainter's writers, is byte-identical;
- the goldens of `encoders_tier0.EXPORT_GOLDENS`, rebuilt and written by `WriteExport` in two
  processes, give the dry run's files, identical across the processes and byte-identical to
  the reference program's files of each export step (r1, and r2 wherever r2 equals r1, decision
  032);
- `parity/semantics/export-processing.json` is what those comparisons derive.
"""

from __future__ import annotations

import hashlib
import importlib.util
import json
import shutil
import subprocess
from pathlib import Path
from typing import Any

import numpy as np
import pytest

from tests.export.conftest import REPO_ROOT

GRID = REPO_ROOT / "tests" / "fixtures" / "meshes" / "grid2x2.obj"
SPHERE = REPO_ROOT / "tests" / "fixtures" / "meshes" / "sphere.obj"
TEMPLATES = REPO_ROOT / "assets" / "templates"

PNG16 = {"fileFormat": "png", "bitDepth": "16", "dithering": False, "paddingAlgorithm": "infinite"}


def run(exe: Path, *args: str) -> list[dict[str, Any]]:
    proc = subprocess.run(
        [str(exe), *args],
        capture_output=True,
        text=True,
        encoding="utf-8",
        timeout=1800,
        check=False,
    )
    assert proc.returncode == 0, proc.stdout + proc.stderr
    return [json.loads(line) for line in proc.stdout.splitlines() if line.strip()]


# ── Round trips and determinism of the encoders ─────────────────────────────


def synthetic_png(width: int, height: int, channels: int) -> np.ndarray:
    """The samples `SyntheticPng` of export_test.cpp encodes."""
    per_row = width * channels
    out = np.empty(per_row * height, np.int64)
    state = 12345
    for i in range(per_row * height):
        state = (state * 1664525 + 1013904223) & 0xFFFFFFFF
        kind = (i // per_row) % 3
        out[i] = i % 65536 if kind == 0 else 32768 if kind == 1 else state >> 16
    return out.reshape(height, width, channels)


def synthetic_exr_bits(width: int, height: int, channels: int) -> np.ndarray:
    """The float32 bit patterns `SyntheticExr` of export_test.cpp encodes."""
    specials = np.array(
        [
            0.0,
            -0.0,
            1.0,
            -1.0,
            1.4e-45,
            3.4028234663852886e38,
            -np.inf,
            np.inf,
            0.0,
            0.0,
            0.333333343,
            65504.0,
            1e-30,
        ],
        np.float32,
    ).view(np.uint32)
    specials[4] = 0x00000001  # denorm_min
    specials[5] = 0x7F7FFFFF  # max
    specials[8] = 0x7FC00001  # quiet NaN with a payload
    specials[9] = 0xFFA00000  # signalling-pattern NaN, sign set
    n = width * height * channels
    i = np.arange(n)
    ramp = (i.astype(np.float32) / np.float32(4093.0) - np.float32(7.5)).astype(np.float32)
    bits = ramp.view(np.uint32).copy()
    k = i % 97
    bits[k < len(specials)] = specials[k[k < len(specials)]]
    return bits.reshape(height, width, channels)


def test_encoders_round_trip_and_repeat_across_processes(
    export_tests: Path, tmp_path: Path
) -> None:
    """3.5, 3.6: PNG 16 and 8 and OpenEXR 32f images (grey, RGB, RGBA) of ramps, runs, noise and
    special floats (signed zero, subnormal, maximum, infinities, NaN payloads), at 1x1 and odd
    sizes: decoded back they equal the encoded values bit for bit (spng and tinyexr in the
    process; independently the repository's own PNG decoder, and OpenEXR's when installed),
    encoding twice gives the same bytes, and two processes write identical files."""
    from tools.images import png

    first = run(export_tests, "roundtrip", str(tmp_path / "a"))
    second = run(export_tests, "roundtrip", str(tmp_path / "b"))
    assert len(first) == 15
    assert [r["sha256"] for r in first] == [r["sha256"] for r in second]
    try:
        import OpenEXR
    except ImportError:
        OpenEXR = None
    for result in first:
        assert result["decoded_equal"] and result["repeat_equal"], result
        data = (tmp_path / "a" / result["name"]).read_bytes()
        assert hashlib.sha256(data).hexdigest() == result["sha256"]
        assert data == (tmp_path / "b" / result["name"]).read_bytes()
        w, h, c = (int(x) for x in result["name"].split("-")[1].split(".")[0].split("x"))
        if result["format"] == "png":
            decoded = png.decode(data).reshape(h, w, c).astype(np.int64)
            expected = synthetic_png(w, h, c)
            if result["name"].endswith("-8.png"):
                assert png.chunks(data)[0][1][8] == 8
                expected = expected & 0xFF
            assert np.array_equal(decoded, expected)
        elif OpenEXR is not None:
            with OpenEXR.File(str(tmp_path / "a" / result["name"]), separate_channels=True) as exr:
                planes = exr.channels()
                names = ["Y"] if c == 1 else ["R", "G", "B", "A"][:c]
                assert sorted(planes) == sorted(names)
                got = np.stack([np.asarray(planes[n].pixels) for n in names], axis=-1)
            assert got.dtype == np.float32
            assert np.array_equal(got.view(np.uint32), synthetic_exr_bits(w, h, c))


# ── WriteExport on CPU projects ─────────────────────────────────────────────


def ramp_codes() -> np.ndarray:
    """Every 16-bit code once: 256 x + y at column x, row y."""
    y, x = np.mgrid[0:256, 0:256]
    codes: np.ndarray = x * 256 + y
    return codes


def ramp_png(path: Path) -> str:
    """A 256x256 grey 16-bit bitmap holding `ramp_codes` (the fill source of `spec`); returns its
    SHA-256. A grey bitmap feeds every channel of a colour channel, and the one-channel channels
    read it without the colour-on-mono texture, which is recorded only for 8-bit images
    (decision 218)."""
    from tools.images import png

    data = png.encode(ramp_codes().astype(np.int64), 16)
    path.write_bytes(data)
    return hashlib.sha256(data).hexdigest()


def spec(tmp: Path, mesh: Path | None = GRID, name: str = "s0", height: bool = True) -> Path:
    """A texture set `name` (the mesh material it covers) of the grid mesh: User0 sRGB8, BaseColor
    sRGB8, Height L16F (empty when not `height`) and SpecularRoughness L16 filled from a ramp
    bitmap, and an empty Normal RGB16F."""
    tmp.mkdir(parents=True, exist_ok=True)
    sha = ramp_png(tmp / "ramp.png")
    bitmap = {"bitmap": sha, "color_space": "Raw"}
    sources = {"User0": bitmap, "BaseColor": bitmap, "Height": bitmap, "SpecularRoughness": bitmap}
    if not height:
        del sources["Height"]
    document: dict[str, Any] = {
        "name": name,
        "resolution": [256, 256],
        "channels": [
            {"type": "User0", "format": "sRGB8"},
            {"type": "BaseColor", "format": "sRGB8"},
            {"type": "Height", "format": "L16F"},
            {"type": "SpecularRoughness", "format": "L16"},
            {"type": "Normal", "format": "RGB16F"},
        ],
        "resources": [{"sha256": sha, "png": "ramp.png"}],
        "layers": [{"kind": "fill", "sources": sources}],
    }
    if mesh is not None:
        document["mesh"] = str(mesh)
    (tmp / "spec.json").write_text(json.dumps(document), encoding="utf-8")
    return tmp / "spec.json"


def chan(dest: str, kind: str, name: str) -> dict[str, str]:
    return {"destChannel": dest, "srcChannel": dest, "srcMapType": kind, "srcMapName": name}


def normal_map(name: str = "Normal_OpenGL") -> list[dict[str, Any]]:
    """One RGB file `$textureSet_n` of the virtual normal `name`."""
    return [{"fileName": "$textureSet_n", "channels": [chan(c, "virtualMap", name) for c in "RGB"]}]


def config(
    out: Path, rules: list[dict[str, Any]] | None = None, root: str = "s0", **params: Any
) -> dict[str, Any]:
    """User0 (RGB, an sRGB8 channel), Roughness (L) and Height (L) of `root`; Height as OpenEXR 32f
    by a rule."""
    return {
        "exportShaderParams": False,
        "exportPath": out.as_posix(),
        "defaultExportPreset": "p",
        "exportPresets": [
            {
                "name": "p",
                "maps": [
                    {
                        "fileName": "$textureSet_User0",
                        "channels": [chan(c, "documentMap", "user0") for c in "RGB"],
                    },
                    {
                        "fileName": "maps/$textureSet_Roughness",
                        "channels": [chan("L", "documentMap", "roughness")],
                    },
                    {
                        "fileName": "$textureSet_Height",
                        "channels": [chan("L", "documentMap", "height")],
                    },
                ],
            }
        ],
        "exportList": [{"rootPath": root}],
        "exportParameters": [
            {"parameters": PNG16 | params},
            {
                "filter": {"outputMaps": ["$textureSet_Height"]},
                "parameters": {"fileFormat": "exr", "bitDepth": "32f"},
            },
            *(rules or []),
        ],
    }


def export(
    exe: Path, spec_path: Path, cfg: dict[str, Any], tmp: Path, templates: Path = TEMPLATES
) -> dict[str, Any]:
    tmp.mkdir(parents=True, exist_ok=True)
    (tmp / "config.json").write_text(json.dumps(cfg), encoding="utf-8")
    [result] = run(exe, "export", str(templates), str(spec_path), str(tmp / "config.json"))
    return result


def inferred_templates(root: Path) -> Path:
    """A copy of the shipped templates in which Blender's BaseColor base is `inferred`. Since
    decision 169 no shipped template has an inferred base; the guard stays for any that would."""
    shutil.copytree(TEMPLATES, root)
    path = root / "blender.json"
    document = json.loads(path.read_text(encoding="utf-8"))
    for channel in document["channels"]:
        if channel["type"] == "BaseColor":
            channel["base_provenance"]["kind"] = "inferred"
    path.write_text(json.dumps(document, indent=2), encoding="utf-8")
    return root


def files_under(root: Path) -> dict[str, bytes]:
    if not root.exists():
        return {}
    return {p.relative_to(root).as_posix(): p.read_bytes() for p in root.rglob("*") if p.is_file()}


def test_written_files_equal_the_dry_run_in_two_processes(
    export_tests: Path, tmp_path: Path
) -> None:
    """3.5: `WriteExport` writes exactly the files of the dry run (`list_project_textures`), in
    sub-folders as named, with the sizes and SHA-256 it reports; two processes write identical
    bytes (PNG16 RGB and L, OpenEXR 32f L)."""
    spec_path = spec(tmp_path / "spec")
    results = []
    for run_id in ("a", "b"):
        out = tmp_path / f"out-{run_id}"
        result = export(export_tests, spec_path, config(out), tmp_path / f"run-{run_id}")
        assert "error" not in result, result
        listed = sorted(
            Path(f).relative_to(out).as_posix() for _, _, fs in result["list"] for f in fs
        )
        written = {f["relativePath"]: f for f in result["written"]}
        on_disk = files_under(out)
        assert (
            listed
            == sorted(written)
            == sorted(on_disk)
            == [
                "maps/s0_Roughness.png",
                "s0_Height.exr",
                "s0_User0.png",
            ]
        )
        for rel, data in on_disk.items():
            assert written[rel]["size"] == len(data)
            assert written[rel]["sha256"] == hashlib.sha256(data).hexdigest()
        results.append(on_disk)
    assert results[0] == results[1]


def test_written_values_follow_the_write_rules(export_tests: Path, tmp_path: Path) -> None:
    """2.5: the PNG16 file of an L16 channel holds its stored codes (the UNORM write rule of their
    operands gives every one of the 65536 codes back), and the OpenEXR file of the L16F Height
    channel is a FLOAT `Y` image."""
    from tools.images import png

    out = tmp_path / "out"
    result = export(export_tests, spec(tmp_path / "spec"), config(out), tmp_path / "run")
    assert "error" not in result, result
    rough = png.decode((out / "maps" / "s0_Roughness.png").read_bytes()).astype(np.int64)
    assert np.array_equal(rough.reshape(256, 256), ramp_codes())
    exr = (out / "s0_Height.exr").read_bytes()
    assert exr.startswith(b"\x76\x2f\x31\x01")
    assert b"channels\x00chlist" in exr and b"Y\x00\x02\x00\x00\x00" in exr


@pytest.mark.parametrize(
    ("params", "rules", "expected"),
    [
        ({"bitDepth": "8", "dithering": True}, None, "dithering at PNG 8 bits"),
        (
            {},
            [{"parameters": {"fileFormat": "exr", "bitDepth": "16f", "dithering": True}}],
            "dithering in OpenEXR",
        ),
        ({"sizeLog2": 7}, None, "resizing 256x256 to 128x128"),
        ({"sizeLog2": [8, 7]}, None, "resizing 256x256 to 256x128"),
        ({"paddingAlgorithm": "color", "dilationDistance": 4}, None, 'the padding "color"'),
        (
            {"paddingAlgorithm": "transparent", "dilationDistance": 4},
            None,
            'the padding "transparent"',
        ),
        ({"paddingAlgorithm": "diffusion", "dilationDistance": 4}, None, 'the padding "diffusion"'),
    ],
)
def test_unrecorded_processing_is_refused_before_writing(
    export_tests: Path,
    tmp_path: Path,
    params: dict[str, Any],
    rules: list[dict[str, Any]] | None,
    expected: str,
) -> None:
    """6.1 (decisions 090 and 103): processing recording R-090 shows but no fit reproduces raises
    NotYetSupported naming it, and nothing exists under exportPath afterwards."""
    out = tmp_path / "out"
    result = export(
        export_tests, spec(tmp_path / "spec"), config(out, rules, **params), tmp_path / "run"
    )
    assert result.get("error") == "NotYetSupported", result
    assert expected in result["message"] and "R-090" in result["message"], result["message"]
    assert files_under(out) == {}


def write_unorm(values: np.ndarray, bits: int) -> np.ndarray:
    """arith::WriteUnorm: clamp, truncate to bits + 4 fractional bits, nearest code, ties down."""
    c = np.clip(np.nan_to_num(values.astype(np.float32), nan=0.0), 0, 1).astype(np.float32)
    j = (c * np.float32(1 << (bits + 4))).astype(np.uint64)
    top, bias = np.uint64((1 << bits) - 1), np.uint64((1 << (bits + 3)) - 1)
    codes: np.ndarray = ((j * top + bias) >> np.uint64(bits + 4)).astype(np.int64)
    return codes


def test_recorded_depths_layouts_and_dithering_are_written(
    export_tests: Path, tmp_path: Path
) -> None:
    """6.1 (decision 103): PNG 8 writes the 8-bit UNORM rule of each value; PNG 16 with
    dithering writes the bytes PNG 16 without it writes; an RGB+A map whose alpha is 1 everywhere
    is written RGB, byte for byte the RGB map; an L+A map with a varying alpha is a grey and alpha
    PNG; an sRGB8 User channel is written to OpenEXR."""
    from tools.images import png

    spec_path = spec(tmp_path / "spec")
    plain = tmp_path / "plain"
    result = export(export_tests, spec_path, config(plain), tmp_path / "run-plain")
    assert "error" not in result, result

    out8 = tmp_path / "png8"
    result = export(export_tests, spec_path, config(out8, bitDepth="8"), tmp_path / "run-8")
    assert "error" not in result, result
    rough = png.decode((out8 / "maps" / "s0_Roughness.png").read_bytes()).astype(np.int64)
    operands = (ramp_codes() / 65535.0).astype(np.float32)
    assert np.array_equal(rough.reshape(256, 256), write_unorm(operands, 8))

    dithered = tmp_path / "dithered"
    cfg = config(dithered, dithering=True)
    cfg["exportParameters"][1]["parameters"]["dithering"] = False  # the OpenEXR Height map
    result = export(export_tests, spec_path, cfg, tmp_path / "run-d")
    assert "error" not in result, result
    assert files_under(dithered) == files_under(plain)

    alpha = tmp_path / "alpha"
    cfg = config(alpha)
    maps = cfg["exportPresets"][0]["maps"]
    maps[0]["channels"].append(chan("A", "defaultMap", "white"))
    maps.append(
        {
            "fileName": "$textureSet_la",
            "channels": [
                chan("L", "documentMap", "height"),
                chan("A", "documentMap", "roughness") | {"srcChannel": "L"},
            ],
        }
    )
    result = export(export_tests, spec_path, cfg, tmp_path / "run-alpha")
    assert "error" not in result, result
    written = files_under(alpha)
    assert written["s0_User0.png"] == files_under(plain)["s0_User0.png"]
    assert written["s0_la.png"][25] == 4  # IHDR colour type: grey and alpha

    exr = tmp_path / "exr"
    cfg = config(exr)
    cfg["exportParameters"][0]["parameters"] |= {"fileFormat": "exr", "bitDepth": "16f"}
    result = export(export_tests, spec_path, cfg, tmp_path / "run-exr")
    assert "error" not in result, result
    assert sorted(files_under(exr)) == ["maps/s0_Roughness.exr", "s0_Height.exr", "s0_User0.exr"]


def test_height_is_written_signed_to_png(export_tests: Path, tmp_path: Path) -> None:
    """6.1 (decision 103): a Height channel is written to PNG as v * 0.5 + 0.5 (its OpenEXR 32f
    value v), at 16 and at 8 bits; OpenEXR 16f holds v rounded toward zero to a half."""
    from tools.images import png
    from tools.images.decode import decode

    pytest.importorskip("OpenEXR")
    spec_path = spec(tmp_path / "spec")
    out = tmp_path / "f32"
    result = export(export_tests, spec_path, config(out), tmp_path / "run")
    assert "error" not in result, result
    height = decode((out / "s0_Height.exr").read_bytes()).values.astype(np.float32)[..., 0]
    for depth in ("16", "8"):
        target = tmp_path / f"png{depth}"
        cfg = config(target, bitDepth=depth)
        cfg["exportParameters"] = cfg["exportParameters"][:1]
        result = export(export_tests, spec_path, cfg, tmp_path / f"run-{depth}")
        assert "error" not in result, result
        codes = png.decode((target / "s0_Height.png").read_bytes()).astype(np.int64)
        expected = write_unorm(height * np.float32(0.5) + np.float32(0.5), int(depth))
        assert np.array_equal(codes.reshape(256, 256), expected)
    half = tmp_path / "f16"
    cfg = config(half)
    cfg["exportParameters"][1]["parameters"]["bitDepth"] = "16f"
    result = export(export_tests, spec_path, cfg, tmp_path / "run-16f")
    assert "error" not in result, result
    stored = decode((half / "s0_Height.exr").read_bytes()).values.astype(np.float32)[..., 0]
    nearest = height.astype(np.float16).astype(np.float32)
    toward_zero = np.where(
        np.abs(nearest) > np.abs(height),
        np.nextafter(nearest.astype(np.float16), np.float16(0)).astype(np.float32),
        nearest,
    )
    assert np.array_equal(stored, toward_zero)


def test_srgb8_material_channels_are_written_encoded(export_tests: Path, tmp_path: Path) -> None:
    """2.6 (decision 126): an sRGB8 BaseColor is written to PNG 16 as the sRGB encode of its linear
    value (the reference program 12.1.5's encode, `tier0.srgb16`) and to OpenEXR 32f linear, equal
    to the sRGB8 User0 read-out of the same bitmap; an sRGB8 material channel no recording shows
    (Diffuse) is refused before writing; a template whose BaseColor base is inferred from its PNG
    export only fails its evaluation (`unsupported_source`) before writing."""
    from tests.support.srgb import srgb16

    pytest.importorskip("OpenEXR", reason="decodes the OpenEXR 32f BaseColor; owner's machine only")
    out = tmp_path / "out"
    cfg = config(out)
    cfg["exportPresets"][0]["maps"] = [
        {"fileName": f"$textureSet_{name}", "channels": [chan(c, "documentMap", m) for c in "RGB"]}
        for name, m in (("base", "basecolor"), ("base32", "basecolor"), ("user", "user0"))
    ]
    cfg["exportParameters"][1]["filter"]["outputMaps"] = ["$textureSet_base32"]
    result = export(export_tests, spec(tmp_path / "spec"), cfg, tmp_path / "run")
    assert "error" not in result, result
    from tests.support.srgb import write16
    from tools.images.decode import decode

    base16 = decode((out / "s0_base.png").read_bytes()).values
    base32 = decode((out / "s0_base32.exr").read_bytes()).values.astype(np.float32)
    user16 = decode((out / "s0_user.png").read_bytes()).values
    assert np.array_equal(base16, srgb16(base32))
    assert np.array_equal(user16, write16(base32))
    assert not np.array_equal(base16, user16)

    document = json.loads((tmp_path / "spec" / "spec.json").read_text(encoding="utf-8"))
    document["channels"].append({"type": "Diffuse", "format": "sRGB8"})
    document["layers"][0]["sources"]["Diffuse"] = document["layers"][0]["sources"]["BaseColor"]
    (tmp_path / "spec" / "diffuse.json").write_text(json.dumps(document), encoding="utf-8")
    out = tmp_path / "diffuse"
    cfg = config(out)
    for c in cfg["exportPresets"][0]["maps"][0]["channels"]:
        c["srcMapName"] = "diffuse"
    result = export(export_tests, tmp_path / "spec" / "diffuse.json", cfg, tmp_path / "run-diffuse")
    assert result.get("error") == "NotYetSupported", result
    assert "the export encoding of the sRGB8 channel Diffuse" in result["message"], result
    assert "decision 126" in result["message"], result
    assert files_under(out) == {}

    document = json.loads((tmp_path / "spec" / "spec.json").read_text(encoding="utf-8"))
    document["template"] = "blender"
    (tmp_path / "spec" / "blender.json").write_text(json.dumps(document), encoding="utf-8")
    out = tmp_path / "inferred"
    cfg = config(out)
    for c in cfg["exportPresets"][0]["maps"][0]["channels"]:
        c["srcMapName"] = "basecolor"
    result = export(
        export_tests,
        tmp_path / "spec" / "blender.json",
        cfg,
        tmp_path / "run-inferred",
        inferred_templates(tmp_path / "templates"),
    )
    # An evaluator refusal (`unsupported_source`, NotYetSupported in the Python API, decision 082)
    # before anything is written.
    assert result.get("error") == "Failure", result
    assert result["message"].startswith("evaluator:unsupported_source"), result
    assert "inferred from its 16-bit PNG export only" in result["message"], result
    assert files_under(out) == {}


@pytest.mark.parametrize("depth", ["8", "16"])
@pytest.mark.parametrize(
    ("channel", "channel_format", "profile", "decision"),
    [
        ("EmissionColor", "L8", "legacy", "204"),
        ("EmissionColor", "L8", "ocio", "204"),
        ("Diffuse", "sRGB8", "legacy", "126"),
    ],
)
def test_canonical_emission_encoding_refuses_unrecorded_domains(
    export_tests: Path,
    tmp_path: Path,
    depth: str,
    channel: str,
    channel_format: str,
    profile: str,
    decision: str,
) -> None:
    """The sRGB8 EmissionColor rule (decisions 126, 422) grants no L8 PNG or other channel."""
    from tests.support.srgb import OCIO_CONFIG_SHA256

    document: dict[str, Any] = {
        "name": "s0",
        "resolution": [256, 256],
        "mesh": str(GRID),
        "color_management": profile,
        "channels": [{"type": channel, "format": channel_format}],
        "resources": [],
        "layers": [
            {
                "kind": "fill",
                "sources": {channel: {"uniform": [0.25, 0.5, 0.75], "color_space": "Working"}},
            }
        ],
    }
    if profile == "ocio":
        document["config_hash"] = OCIO_CONFIG_SHA256
    spec_path = tmp_path / "spec.json"
    spec_path.write_text(json.dumps(document), encoding="utf-8")
    out = tmp_path / "out"
    cfg = config(out, bitDepth=depth)
    cfg["exportPresets"][0]["maps"] = [
        {
            "fileName": "$textureSet_guard",
            "channels": [chan(component, "documentMap", channel.lower()) for component in "RGB"],
        }
    ]
    cfg["exportParameters"] = [{"parameters": {**PNG16, "bitDepth": depth}}]
    result = export(export_tests, spec_path, cfg, tmp_path / "run")
    assert result.get("error") == "NotYetSupported", result
    assert f"encoding of the {channel_format} channel {channel}" in result["message"], result
    assert f"decision {decision}" in result["message"], result
    assert files_under(out) == {}


def test_l8_material_channels_are_written_encoded(export_tests: Path, tmp_path: Path) -> None:
    """Decision 204: an empty L8 BaseColor (float32(0.8)) and Specular (float32(10/255), its
    channel default) are written to PNG with the sRGB encode of the linear value in R, B and L and
    the linear write in G, as the reference program's export-l8-material files hold them (s3, r1 and
    r2). Under OCIO, or in any other file than the RGB or L file of the one channel each letter
    reading its own, the PNG is refused before writing; their OpenEXR files hold the linear
    value."""
    document = {
        "name": "s0",
        "resolution": [256, 256],
        "mesh": str(GRID),
        "channels": [{"type": "BaseColor", "format": "L8"}, {"type": "Specular", "format": "L8"}],
        "resources": [],
        "layers": [],
    }
    (tmp_path / "spec").mkdir()
    spec_path = tmp_path / "spec" / "l8.json"
    spec_path.write_text(json.dumps(document), encoding="utf-8")

    def preset(out: Path, maps: dict[str, list[dict[str, str]]], **params: Any) -> dict[str, Any]:
        cfg = config(out, **params)
        cfg["exportPresets"][0]["maps"] = [
            {"fileName": f"$textureSet_{name}", "channels": channels}
            for name, channels in maps.items()
        ]
        cfg["exportParameters"] = cfg["exportParameters"][:1]
        return cfg

    from tools.images.decode import decode

    written = {
        "base": [chan(c, "documentMap", "basecolor") for c in "RGB"],
        "spec": [chan(c, "documentMap", "specular") for c in "RGB"],
        "specL": [chan("L", "documentMap", "specular")],
    }
    expected = {
        ("16", "base"): [59397, 52428, 59397],
        ("16", "spec"): [14330, 2570, 14330],
        ("16", "specL"): [14330],
        ("8", "base"): [231, 204, 231],
        ("8", "spec"): [56, 10, 56],
        ("8", "specL"): [56],
    }
    for depth in ("8", "16"):
        out = tmp_path / f"png{depth}"
        cfg = preset(out, written, bitDepth=depth)
        result = export(export_tests, spec_path, cfg, tmp_path / f"run{depth}")
        assert "error" not in result, result
        for name in written:
            values = decode((out / f"s0_{name}.png").read_bytes()).values
            unique = np.unique(values.reshape(-1, values.shape[-1]), axis=0).tolist()
            assert unique == [expected[(depth, name)]], (depth, name, unique)

    out = tmp_path / "exr"
    cfg = preset(out, {"spec": written["spec"]}, fileFormat="exr", bitDepth="32f")
    result = export(export_tests, spec_path, cfg, tmp_path / "run-exr")
    assert "error" not in result, result
    if importlib.util.find_spec("OpenEXR") is not None:
        values = decode((out / "s0_spec.exr").read_bytes()).values.astype(np.float32)
        assert np.all(values == np.float32(10 / 255)), np.unique(values)

    swapped = [
        {**chan("R", "documentMap", "specular"), "srcChannel": "G"},
        chan("G", "documentMap", "specular"),
        chan("B", "documentMap", "specular"),
    ]
    mixed = [chan("R", "documentMap", "specular"), *written["base"][1:]]
    refusals = [
        ("swapped", spec_path, {"spec": swapped}, "other than the channel's own"),
        ("mixed", spec_path, {"spec": mixed}, "other than the channel's own"),
    ]
    from tests.support.srgb import OCIO_CONFIG_SHA256

    ocio = dict(document, color_management="ocio", config_hash=OCIO_CONFIG_SHA256)
    ocio_path = tmp_path / "spec" / "ocio.json"
    ocio_path.write_text(json.dumps(ocio), encoding="utf-8")
    refusals.append(("ocio", ocio_path, {"spec": written["spec"]}, "under OCIO is not recorded"))
    for label, path, maps, phrase in refusals:
        out = tmp_path / label
        result = export(export_tests, path, preset(out, maps), tmp_path / f"run-{label}")
        assert result.get("error") == "NotYetSupported", (label, result)
        assert "the PNG encoding of the L8 channel Specular" in result["message"], result
        assert phrase in result["message"] and "decision 204" in result["message"], result
        assert files_under(out) == {}, label


def test_no_export_reads_an_inferred_template_base(export_tests: Path, tmp_path: Path) -> None:
    """2.6 (decision 126): on a template whose BaseColor base is inferred (Blender, in a copy of
    the templates: since decision 169 no shipped template has an inferred base), every
    export source that reads BaseColor fails its evaluation (`unsupported_source`) before anything
    is written: the documentMap on sRGB8 and on RGB16, and the diagnosticMap sources isolated,
    contribution, regionStats, materialView and materialLeaks of BaseColor (leaks compare the
    channel's full and solo read-outs). On the default template, whose base is observed, the same
    diagnostic sources are written. Specular and Emissive added in a format other than sRGB8 and L8
    fail with `missing_base_value`: their channel defaults are recorded on those formats only."""

    def variant(name: str, template: str | None, basecolor: str = "sRGB8") -> Path:
        document = json.loads(spec(tmp_path / "spec").read_text(encoding="utf-8"))
        if template is not None:
            document["template"] = template
        for c in document["channels"]:
            if c["type"] == "BaseColor":
                c["format"] = basecolor
        document["layers"][0]["uid"] = 501
        path = tmp_path / "spec" / f"{name}.json"
        path.write_text(json.dumps(document), encoding="utf-8")
        return path

    def single(out: Path, kind: str, source: str, layout: str = "RGB") -> dict[str, Any]:
        cfg = config(out)
        letters = "L" if layout == "L" else "RGB"
        cfg["exportPresets"][0]["maps"] = [
            {"fileName": "$textureSet_x", "channels": [chan(c, kind, source) for c in letters]}
        ]
        cfg["exportParameters"] = cfg["exportParameters"][:1]
        return cfg

    sources = [
        ("documentMap", "basecolor", "RGB"),
        ("diagnosticMap", "isolated/BaseColor/501", "RGB"),
        ("diagnosticMap", "contribution/BaseColor/501", "RGB"),
        ("diagnosticMap", "regionStats/BaseColor/501", "L"),
        ("diagnosticMap", "materialView/BaseColor/501", "RGB"),
        ("diagnosticMap", "materialLeaks/BaseColor/501", "L"),
    ]
    templates = inferred_templates(tmp_path / "templates")
    cases = [(variant("blender", "blender"), *src) for src in sources]
    cases.append((variant("blender-rgb16", "blender", "RGB16"), *sources[0]))
    for i, (spec_path, kind, source, layout) in enumerate(cases):
        out = tmp_path / f"inferred{i}"
        result = export(
            export_tests,
            spec_path,
            single(out, kind, source, layout),
            tmp_path / f"r{i}",
            templates,
        )
        assert result.get("error") == "Failure", (source, result)
        assert result["message"].startswith("evaluator:unsupported_source"), (source, result)
        assert "BaseColor in template 'blender' is inferred" in result["message"], result
        assert files_under(out) == {}, source
    default = variant("default", None)
    for i, (kind, source, layout) in enumerate(sources[1:]):
        out = tmp_path / f"observed{i}"
        result = export(
            export_tests, default, single(out, kind, source, layout), tmp_path / f"o{i}"
        )
        assert "error" not in result, (source, result)
        assert files_under(out), source

    # Specular and Emissive added in a format other than sRGB8 and L8: their channel defaults are
    # recorded on those formats only, so the evaluation fails (`missing_base_value`) before
    # anything is written.
    for channel, fmt in (("Specular", "RGB16"), ("Emissive", "RGB16"), ("Specular", "L16")):
        document = json.loads((tmp_path / "spec" / "default.json").read_text(encoding="utf-8"))
        document["channels"].append({"type": channel, "format": fmt})
        path = tmp_path / "spec" / f"{channel}-{fmt}.json"
        path.write_text(json.dumps(document), encoding="utf-8")
        out = tmp_path / f"added-{channel}-{fmt}"
        layout = "L" if fmt.startswith("L") else "RGB"
        cfg = single(out, "documentMap", channel.lower(), layout)
        result = export(export_tests, path, cfg, tmp_path / f"a-{channel}-{fmt}")
        assert result.get("error") == "Failure", (channel, fmt, result)
        assert result["message"].startswith("evaluator:missing_base_value"), (channel, result)
        assert "recorded as sRGB8 and L8 only" in result["message"], (channel, result)
        assert files_under(out) == {}, (channel, fmt)


def test_padding_on_islands(export_tests: Path, tmp_path: Path) -> None:
    """2.2 (decision 090) and decision 414: on the sphere, whose UV islands leave texels uncovered:
    - `passthrough` writes every texel's evaluated value (the L16 roughness holds the ramp's codes
      inside and outside the islands);
    - `infinite` is written by the production export under the owner's EXC-013 (every covered
      texel exact, the padding outside the coverage free): the covered texels keep their
      evaluated values, the uncovered ones hold the padding of padding.h, and the OpenEXR 32f
      Height (an L16F document channel) equals that padding written independently
      (`padding_reference`: the ring of decisions 267 to 279 over the sphere's triangles with the
      raw chain of a 16-bit float channel, decision 409, then the jump flood, stored as halves
      toward zero), value for value, over the coverage of `tests.support.coverage`;
    - its published receipt is conformant (no `non_conformant`), valid against its schema, and
      lists EXC-013 version 1 (decision 414) in `exceptions_relied_on` with every padded file; its
      manifest export block names it in `open_items`; the grid, whose coverage is complete,
      relies on nothing;
    - without a texturing mesh the export fails before writing."""
    from jsonschema import Draft202012Validator

    from tests.export import padding_reference
    from tests.support.coverage import coverage, obj_triangles
    from tests.support.numbers import half_toward_zero
    from tools.images import png
    from tools.images.decode import decode

    covered = coverage(obj_triangles(SPHERE, "uzp_sphere"), 256, 256)
    assert 0 < covered.sum() < covered.size
    sphere = spec(tmp_path / "sphere", SPHERE, "uzp_sphere")
    passthrough = tmp_path / "passthrough"
    cfg = config(passthrough, root="uzp_sphere", paddingAlgorithm="passthrough")
    result = export(export_tests, sphere, cfg, tmp_path / "run-passthrough")
    assert "error" not in result, result
    rough = png.decode((passthrough / "maps" / "uzp_sphere_Roughness.png").read_bytes())
    assert np.array_equal(rough.astype(np.int64).reshape(256, 256), ramp_codes())
    evaluated = decode((passthrough / "uzp_sphere_Height.exr").read_bytes()).values

    out = tmp_path / "infinite"
    cfg = config(out, root="uzp_sphere")
    result = export(export_tests, sphere, cfg, tmp_path / "run-infinite")
    assert "error" not in result, result
    codes = png.decode((out / "maps" / "uzp_sphere_Roughness.png").read_bytes())
    padded = codes.astype(np.int64).reshape(256, 256)
    assert np.array_equal(padded[covered], ramp_codes()[covered])
    assert not np.array_equal(padded[~covered], ramp_codes()[~covered])
    height = decode((out / "uzp_sphere_Height.exr").read_bytes()).values
    height, evaluated = height.reshape(256, 256, -1), evaluated.reshape(256, 256, -1)
    raw = padding_reference.padding(evaluated.astype(np.float32), SPHERE, "uzp_sphere", False)
    expected = half_toward_zero(raw)
    assert np.array_equal(height.astype(np.float32).view(np.uint32), expected.view(np.uint32))

    schema = REPO_ROOT / "src" / "export" / "schema" / "receipt.schema.json"
    validator = Draft202012Validator(json.loads(schema.read_text(encoding="utf-8")))
    for name, spec_path, root, relied in (
        ("sphere", sphere, "uzp_sphere", True),
        ("grid", spec(tmp_path / "grid"), "s0", False),
    ):
        published = tmp_path / f"published-{name}"
        run_dir = tmp_path / f"run-publish-{name}"
        run_dir.mkdir()
        cfg_path = run_dir / "config.json"
        cfg_path.write_text(json.dumps(config(published, root=root)), encoding="utf-8")
        [result] = run(export_tests, "publish", str(TEMPLATES), str(spec_path), str(cfg_path))
        assert "error" not in result, (name, result)
        receipt_path = published / "generations" / result["generation"] / "receipt.json"
        receipt = json.loads(receipt_path.read_text(encoding="utf-8"))
        assert [e.message for e in validator.iter_errors(receipt)] == [], name
        assert "non_conformant" not in receipt, name
        items = receipt["manifest_export"]["open_items"]
        if not relied:
            assert "exceptions_relied_on" not in receipt, name
            assert not any("EXC-013" in item for item in items), items
            continue
        [relied_on] = receipt["exceptions_relied_on"]
        identity = (relied_on["exception_id"], relied_on["version"], relied_on["decision"])
        assert identity == ("EXC-013", 1, "414"), relied_on
        assert sorted(relied_on["paths"]) == sorted(f["relativePath"] for f in result["files"])
        assert any(item.startswith("RELIES ON EXC-013 v1 (decision 414)") for item in items), items

    out = tmp_path / "no-mesh"
    result = export(export_tests, spec(tmp_path / "bare", None), config(out), tmp_path / "run-bare")
    assert result.get("error") == "Failure" and "no texturing mesh" in result["message"], result
    assert files_under(out) == {}


def test_virtual_normal_on_islands(export_tests: Path, tmp_path: Path) -> None:
    """B18 (decision 245) and decision 417: on the sphere, whose UV islands leave texels uncovered,
    a combined virtual normal reads the Height outside the islands at its island-edge texels:
    - under `infinite`, a file of Normal_OpenGL or Normal_DirectX alone, its Height having a layer,
      is written by the production export under the owner's EXC-014: its bytes are the diagnostic
      measure export's (decision 308's rule), which bypasses nothing for it; its published receipt
      is conformant, valid, relies on EXC-013 and on EXC-014 for that file, and its manifest export
      block names both; so is the pipeline's five-map export holding one, EXC-014 naming only its
      Normal;
    - with no layer on the Height it stays refused under `infinite` (decision 245 section 2),
      naming the empty Height, decision 245 and decision 417, nothing written;
    - under `passthrough` it stays refused, with a Height layer and without, as does every
      diagnosticMap that isolates, compares or summarises one (`regionStats` a statistics file),
      and a file mixing a combined virtual normal with another source;
    - on the grid, whose coverage is complete, the same sources are written."""
    from jsonschema import Draft202012Validator

    def variant(name: str, mesh: Path, set_name: str, height: bool) -> Path:
        path = spec(tmp_path / name, mesh, set_name, height=height)
        document = json.loads(path.read_text(encoding="utf-8"))
        document["layers"][0]["uid"] = 501
        path.write_text(json.dumps(document), encoding="utf-8")
        return path

    def single(out: Path, root: str, kind: str, source: str, padding: str) -> dict[str, Any]:
        cfg = config(out, root=root, paddingAlgorithm=padding)
        letters = "L" if source.startswith("regionStats/") else "RGB"
        cfg["exportPresets"][0]["maps"] = [
            {"fileName": "$textureSet_n", "channels": [chan(c, kind, source) for c in letters]}
        ]
        cfg["exportParameters"] = cfg["exportParameters"][:1]
        return cfg

    def refused(result: dict[str, Any], out: Path, case: str) -> str:
        assert result.get("error") == "NotYetSupported", (case, result)
        message = str(result["message"])
        assert "whose UV islands do not cover the whole tile" in message, message
        assert "phase4.1_export-island-padding-exact" in message, message
        assert "decision 245" in message, message
        assert files_under(out) == {}, case
        return message

    schema = REPO_ROOT / "src" / "export" / "schema" / "receipt.schema.json"
    validator = Draft202012Validator(json.loads(schema.read_text(encoding="utf-8")))

    def published(
        project: Path, cfg: dict[str, Any], name: str
    ) -> tuple[dict[str, Any], dict[str, Any]]:
        run_dir = tmp_path / f"run-publish-{name}"
        run_dir.mkdir()
        (run_dir / "config.json").write_text(json.dumps(cfg), encoding="utf-8")
        args = ("publish", str(TEMPLATES), str(project), str(run_dir / "config.json"))
        [result] = run(export_tests, *args)
        assert "error" not in result, (name, result)
        out = Path(cfg["exportPath"])
        receipt_path = out / "generations" / result["generation"] / "receipt.json"
        receipt = json.loads(receipt_path.read_text(encoding="utf-8"))
        assert [e.message for e in validator.iter_errors(receipt)] == [], name
        assert "non_conformant" not in receipt, name
        return result, receipt

    def relied(receipt: dict[str, Any]) -> dict[str, list[str]]:
        found = {}
        for entry in receipt["exceptions_relied_on"]:
            identity = (entry["exception_id"], entry["version"], entry["decision"])
            assert identity in (("EXC-013", 1, "414"), ("EXC-014", 1, "417")), entry
            found[entry["exception_id"]] = sorted(entry["paths"])
        items = receipt["manifest_export"]["open_items"]
        assert any(i.startswith("RELIES ON EXC-013 v1 (decision 414)") for i in items), items
        assert any(i.startswith("RELIES ON EXC-014 v1 (decision 417)") for i in items), items
        return found

    sources = [
        ("virtualMap", "Normal_OpenGL"),
        ("virtualMap", "Normal_DirectX"),
        ("diagnosticMap", "isolated/Normal_OpenGL/501"),
        ("diagnosticMap", "contribution/Normal_DirectX/501"),
        ("diagnosticMap", "regionStats/Normal_OpenGL/501"),
    ]
    relief = variant("sphere", SPHERE, "uzp_sphere", height=True)
    flat = variant("sphere-flat", SPHERE, "uzp_sphere", height=False)
    for label, project in (("relief", relief), ("flat", flat)):
        for kind, source in sources:
            for padding in ("infinite", "passthrough"):
                case = f"{label}-{source.replace('/', '-')}-{padding}"
                out = tmp_path / case
                cfg = single(out, "uzp_sphere", kind, source, padding)
                result = export(export_tests, project, cfg, tmp_path / f"run-{case}")
                lifted = kind == "virtualMap" and padding == "infinite"
                if lifted and label == "relief":
                    assert "error" not in result, (case, result)
                    assert sorted(files_under(out)) == ["uzp_sphere_n.png"], case
                    measure = tmp_path / f"measure-{case}"
                    measure_cfg = tmp_path / f"run-{case}" / "measure.json"
                    measure_cfg.write_text(
                        json.dumps(single(measure, "uzp_sphere", kind, source, padding)),
                        encoding="utf-8",
                    )
                    [diagnostic] = run(
                        export_tests,
                        "export-diagnostic",
                        str(TEMPLATES),
                        str(project),
                        str(measure_cfg),
                    )
                    assert "error" not in diagnostic, (case, diagnostic)
                    [written] = diagnostic["written"]
                    assert written["bypassed"] == [], written
                    production = (out / "uzp_sphere_n.png").read_bytes()
                    assert (measure / "uzp_sphere_n.png").read_bytes() == production, case
                    pub = single(tmp_path / f"pub-{case}", "uzp_sphere", kind, source, padding)
                    _, receipt = published(project, pub, case)
                    both = {"EXC-013": ["uzp_sphere_n.png"], "EXC-014": ["uzp_sphere_n.png"]}
                    assert relied(receipt) == both, receipt["exceptions_relied_on"]
                    continue
                message = refused(result, out, case)
                if lifted:  # decision 245 section 2: the empty Height
                    assert "its stack's Height has no layer" in message, message
                    assert "decision 417" in message, message
                    continue
                assert f'the {kind} "{source}" reads the combined virtual normal' in message
                assert "island-edge texels" in message and "recording R-090" in message, message
                assert "no recording shows it for a Height without layers" in message, message

    # A file mixing a combined virtual normal with another source stays refused (decision 417).
    out = tmp_path / "mixed"
    cfg = single(out, "uzp_sphere", "virtualMap", "Normal_OpenGL", "infinite")
    cfg["exportPresets"][0]["maps"][0]["channels"][2] = {
        "destChannel": "B",
        "srcChannel": "L",
        "srcMapType": "documentMap",
        "srcMapName": "roughness",
    }
    message = refused(export(export_tests, relief, cfg, tmp_path / "run-mixed"), out, "mixed")
    assert "island-edge texels" in message, message

    # The five-map export: written under `infinite`, EXC-014 naming only its Normal; refused as a
    # whole by its Normal under `passthrough`.
    cfg = config(tmp_path / "five-infinite", root="uzp_sphere")
    cfg["exportPresets"][0]["maps"] += normal_map()
    result, receipt = published(relief, cfg, "five-infinite")
    paths = sorted(f["relativePath"] for f in result["files"])
    assert "uzp_sphere_n.png" in paths and len(paths) > 1, paths
    found = relied(receipt)
    assert found == {"EXC-013": paths, "EXC-014": ["uzp_sphere_n.png"]}, found
    out = tmp_path / "five-passthrough"
    cfg = config(out, root="uzp_sphere", paddingAlgorithm="passthrough")
    cfg["exportPresets"][0]["maps"] += normal_map()
    result = export(export_tests, relief, cfg, tmp_path / "run-five-passthrough")
    assert "island-edge texels" in refused(result, out, "five-passthrough")

    grid = variant("grid", GRID, "s0", height=False)
    for kind, source in sources:
        case = f"grid-{source.replace('/', '-')}"
        out = tmp_path / case
        cfg = single(out, "s0", kind, source, "infinite")
        result = export(export_tests, grid, cfg, tmp_path / f"run-{case}")
        assert "error" not in result, (case, result)
        assert len(files_under(out)) == 1, case


# ── Tier 0 (owner's machine) ─────────────────────────────────────────────────
