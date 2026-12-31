"""The export cases of `test_export_goldens.py`: projects made of rasters written by a formula,
the configurations that export them, and what identifies the result.

A case is a texture set (`Case.spec`, the evaluator's project document, `export_test.cpp`) and an
export configuration (`Case.config`). `exported` runs `WriteExport` on it and returns, per written
file, its SHA-256 and that of its decoded values: when only the first differs, the encoder or its
compression changed; when both do, the picture did.
"""

from __future__ import annotations

import hashlib
import json
import subprocess
from collections.abc import Callable
from dataclasses import dataclass, field
from functools import cache
from pathlib import Path
from typing import Any

import numpy as np
import numpy.typing as npt

from tools.images import png
from tools.images.decode import decode

REPO_ROOT = Path(__file__).resolve().parents[2]
TEMPLATES = REPO_ROOT / "assets" / "templates"
MESHES = REPO_ROOT / "tests" / "fixtures" / "meshes"
SIDE = 256

Codes = npt.NDArray[np.int64]


# ── The rasters: 16-bit codes, integer arithmetic only ──────────────────────


def _ramp() -> Codes:
    """Every 16-bit code once: the neighbours to the right are 256 codes apart."""
    y, x = np.mgrid[0:SIDE, 0:SIDE]
    codes: Codes = (x * 256 + y).astype(np.int64)
    return codes


def _colour() -> Codes:
    """Every code once in each channel, in three orders."""
    ramp = _ramp()
    return np.stack([ramp, ramp.T, 65535 - ramp[:, ::-1].T], axis=-1)


def _dome() -> Codes:
    """A smooth dome with a step across it: slopes of both signs and an edge."""
    y, x = np.mgrid[0:SIDE, 0:SIDE].astype(np.int64)
    dome = x * (SIDE - 1 - x) * y * (SIDE - 1 - y) // 8130
    codes: Codes = np.minimum(dome + 8000 * (x > 160), 65535)
    return codes


def _bumps() -> Codes:
    """A tangent-space normal map of 32-texel pyramids: the slopes (+-1/4, +-1/4, 1)."""
    y, x = np.mgrid[0:SIDE, 0:SIDE]
    flat = np.full((SIDE, SIDE), 32768 + 30894, np.int64)
    return np.stack(
        [
            32768 + np.where(x % 32 < 16, -7723, 7723),
            32768 + np.where(y % 32 < 16, 7723, -7723),
            flat,
        ],
        axis=-1,
    )


def _shade() -> Codes:
    """Grey in blocks of 4 x 8 texels."""
    y, x = np.mgrid[0:SIDE, 0:SIDE]
    codes: Codes = (24000 + 500 * (x // 4) + 100 * (y // 8)).astype(np.int64)
    return codes


RASTERS: dict[str, Callable[[], Codes]] = {
    "ramp": _ramp,
    "colour": _colour,
    "dome": _dome,
    "bumps": _bumps,
    "shade": _shade,
}


@cache
def raster(name: str) -> tuple[bytes, str]:
    """The PNG 16 file of a raster and its SHA-256, by which a project names it."""
    data = png.encode(RASTERS[name](), 16)
    return data, hashlib.sha256(data).hexdigest()


# ── The cases ───────────────────────────────────────────────────────────────


@dataclass(frozen=True)
class Case:
    """`channels`: type -> (format, the raster of its fill and its colour space, or None)."""

    channels: dict[str, tuple[str, tuple[str, str] | None]]
    config: dict[str, Any]
    mesh: str = "bevelled-cube.obj"
    texture_set: str = "uzp_bevelled_cube"
    project: dict[str, Any] = field(default_factory=dict)
    mesh_maps: dict[str, str] = field(default_factory=dict)

    def spec(self, folder: Path) -> dict[str, Any]:
        """The project document; its bitmaps are written into `folder`."""
        sources = {t: source for t, (_, source) in self.channels.items() if source}
        rasters = {name for name, _ in sources.values()} | set(self.mesh_maps.values())
        for name in rasters:
            (folder / f"{name}.png").write_bytes(raster(name)[0])
        fill = {
            t: {"bitmap": raster(name)[1], "color_space": space}
            for t, (name, space) in sources.items()
        }
        return {
            "name": self.texture_set,
            "resolution": [SIDE, SIDE],
            "channels": [{"type": t, "format": f} for t, (f, _) in self.channels.items()],
            "resources": [
                {"sha256": raster(name)[1], "png": f"{name}.png"} for name in sorted(rasters)
            ],
            "layers": [{"kind": "fill", "sources": fill, "active_channels": sorted(fill)}],
            "mesh": str(MESHES / self.mesh),
            "mesh_maps": {usage: raster(name)[1] for usage, name in self.mesh_maps.items()},
            **self.project,
        }


# A square covered whole: nothing to pad. The default is the cube, whose UV islands leave gaps.
SQUARE: dict[str, Any] = {"mesh": "grid2x2.obj", "texture_set": "s0"}
# A template with an Opacity channel; the default one has none.
BLEND = {"template": "pbr-metallic-roughness-alpha-blend"}

GREY = ("ramp", "Raw")
COLOUR = ("colour", "Raw")
CHANNELS: dict[str, tuple[str, tuple[str, str] | None]] = {
    "BaseColor": ("sRGB8", COLOUR),
    "SpecularRoughness": ("L8", GREY),
    "BaseMetalness": ("L8", ("shade", "Raw")),
    "Opacity": ("L8", GREY),
    "Emissive": ("sRGB8", COLOUR),
    "SpecularWeight": ("L8", GREY),
    "Height": ("L16F", ("dome", "DataSigned")),
    "Normal": ("RGB16F", ("bumps", "NormalXYZLeft")),
}
# One channel of each stored format, each holding every 16-bit code before it is stored.
STORED: dict[str, tuple[str, tuple[str, str] | None]] = {
    "User0": ("RGB16", COLOUR),
    "User1": ("L16", GREY),
    "User2": ("RGB8", COLOUR),
    "User3": ("L8", GREY),
    "User4": ("RGB16F", COLOUR),
    "User5": ("sRGB8", COLOUR),
    "Height": ("L16F", ("ramp", "DataSigned")),
}


def channel(dest: str, kind: str, name: str, source: str = "") -> dict[str, str]:
    return {
        "destChannel": dest,
        "srcChannel": source or dest,
        "srcMapType": kind,
        "srcMapName": name,
    }


def one_map(name: str, letters: str, kind: str = "documentMap") -> dict[str, Any]:
    """The file `<set>_<name>` with the channels `letters` of a map."""
    return {
        "fileName": f"$textureSet_{name}",
        "channels": [
            channel(c, kind, name if kind == "virtualMap" else name.lower()) for c in letters
        ],
    }


def maps_config(maps: list[dict[str, Any]], **parameters: Any) -> dict[str, Any]:
    return {
        "exportShaderParams": False,
        "defaultExportPreset": "p",
        "exportPresets": [{"name": "p", "maps": maps}],
        "exportParameters": [
            {
                "parameters": {
                    "fileFormat": "png",
                    "bitDepth": "16",
                    "dithering": False,
                    "paddingAlgorithm": "infinite",
                    **parameters,
                }
            }
        ],
    }


FORMATS: dict[str, dict[str, Any]] = {
    "png8": {"bitDepth": "8"},
    "png8-dithered": {"bitDepth": "8", "dithering": True},
    "png16": {},
    "exr16f": {"fileFormat": "exr", "bitDepth": "16f"},
    "exr32f": {"fileFormat": "exr", "bitDepth": "32f"},
    "tga8": {"fileFormat": "tga", "bitDepth": "8"},
}


def _stored(name: str) -> dict[str, tuple[str, tuple[str, str] | None]]:
    return {name: STORED[name]}


def _letters(name: str) -> str:
    return "L" if STORED[name][0].startswith("L") else "RGB"


def _takes(file: str, name: str) -> bool:
    """Whether the export writes the stored format `name` as `file` (the others are refused)."""
    if file == "tga8":
        return _letters(name) == "RGB"
    return file != "png8-dithered" or name == "User0"


def encoder_cases() -> dict[str, Case]:
    """Every stored format through every file format, on a square covered whole: the values are the
    write rule's (the rounding to 8 and 16 bits, the sRGB encode, the dither) and nothing else."""
    cases = {
        f"encode-{file}-{name.lower()}": Case(
            _stored(name), maps_config([one_map(name, _letters(name))], **parameters), **SQUARE
        )
        for file, parameters in FORMATS.items()
        for name in STORED
        if _takes(file, name)
    }
    base = {"BaseColor": CHANNELS["BaseColor"]}
    cases["encode-png8-dithered-basecolor"] = Case(
        base, maps_config([one_map("BaseColor", "RGB")], **FORMATS["png8-dithered"]), **SQUARE
    )
    alpha = one_map("BaseColor", "RGB")
    alpha["channels"].append(channel("A", "documentMap", "opacity", "L"))
    for file, parameters in FORMATS.items():
        if file != "png8-dithered":
            cases[f"encode-{file}-alpha"] = Case(
                {**base, "Opacity": CHANNELS["Opacity"]},
                maps_config([alpha], **parameters),
                project=BLEND,
                **SQUARE,
            )
    return cases


def padding_cases() -> dict[str, Case]:
    """The two padding modes the export has, on the cube's islands, for a colour, a grey, a float
    and a normal map (a normal map has no unpadded form there). The modes with a distance are
    refused: `test_unrecorded_processing_is_refused_before_writing`."""
    maps = [
        one_map("User0", "RGB"),
        one_map("BaseColor", "RGB"),
        one_map("Roughness", "L"),
        one_map("Height", "L"),
        one_map("Normal_OpenGL", "RGB", "virtualMap"),
    ]
    channels = {"User0": STORED["User0"], **CHANNELS}
    return {
        f"padding-{mode}-{file}-{m['fileName'].removeprefix('$textureSet_').lower()}": Case(
            channels, maps_config([m], paddingAlgorithm=mode, **FORMATS[file]), project=BLEND
        )
        for mode in ("infinite", "passthrough")
        for file in ("png8", "png16", "exr32f")
        for m in maps
        if mode == "infinite" or m["channels"][0]["srcMapType"] == "documentMap"
    }


CASES: dict[str, Case] = {**encoder_cases(), **padding_cases()}


# ── Running a case ──────────────────────────────────────────────────────────


def pixels(data: bytes) -> str:
    """SHA-256 of a PNG or OpenEXR file's shape and decoded values."""
    values = decode(data).values
    shape = "x".join(map(str, values.shape)) + str(values.dtype)
    return hashlib.sha256(shape.encode() + np.ascontiguousarray(values).tobytes()).hexdigest()


def exported(exe: Path, case: Case, folder: Path) -> dict[str, Any]:
    """What `goldens.json` holds of `case`, exported into `folder` (it must exist)."""
    out = folder / "out"
    config = {
        **case.config,
        "exportPath": out.as_posix(),
        "exportList": [{"rootPath": case.texture_set}],
    }
    (folder / "spec.json").write_text(json.dumps(case.spec(folder)), encoding="utf-8")
    (folder / "config.json").write_text(json.dumps(config), encoding="utf-8")
    process = subprocess.run(
        [
            str(exe),
            "export",
            str(TEMPLATES),
            str(folder / "spec.json"),
            str(folder / "config.json"),
        ],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=1800,
        check=False,
    )
    assert process.returncode == 0, process.stdout + process.stderr
    result = json.loads(process.stdout)
    assert "error" not in result, result
    files = {}
    for written in result["written"]:
        data = (out / written["relativePath"]).read_bytes()
        digest = hashlib.sha256(data).hexdigest()
        assert written["sha256"] == digest, written
        files[written["relativePath"]] = {"sha256": digest, "pixels": pixels(data)}
    return dict(sorted(files.items()))
