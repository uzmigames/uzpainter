"""What a colour export writes: the sRGB encode and the 16-bit write rule in numpy, against which
the tests read the files, and the values of the planned files."""

from __future__ import annotations

import json
import subprocess
import zlib
from pathlib import Path
from typing import Any

import numpy as np

TEMPLATES_DIR = Path(__file__).resolve().parents[2] / "assets" / "templates"

REPO_ROOT = Path(__file__).resolve().parents[2]


def write16(values: np.ndarray) -> np.ndarray:
    """The 16-bit export of float32 values: the UNORM write rule (arith::WriteUnorm): truncated to
    16 + 4 fractional bits, then the nearest code with ties down."""
    j = np.floor(np.clip(np.asarray(values, np.float64), 0.0, 1.0) * float(1 << 20)).astype(
        np.int64
    )
    codes: np.ndarray = (j * 65535 + (1 << 19) - 1) >> 20
    return codes


def _hw_table(name: str) -> np.ndarray:
    raw = zlib.decompress(
        (REPO_ROOT / "src" / "evaluator" / "tables" / f"hw-{name}.zlib").read_bytes()
    )
    deltas = np.frombuffer(raw, np.uint32)
    with np.errstate(over="ignore"):
        table: np.ndarray = np.cumsum(np.cumsum(deltas, dtype=np.uint32), dtype=np.uint32).view(
            np.float32
        )
    return table


def _hw_log2(x: np.ndarray) -> np.ndarray:
    hi, lo = _hw_table("lg2-hi"), _hw_table("lg2-lo")
    bits = np.asarray(x, np.float32).view(np.uint32)
    e = ((bits >> 23) & 0xFF).astype(np.int64) - 127
    m = bits & 0x7FFFFF
    h, low = hi[m].astype(np.float64), lo[m].astype(np.float64)
    r = np.where(e >= 1, e + h, np.where(e == 0, h, np.where(e == -1, low, (e + 1) + low)))
    f = r.astype(np.float32)  # then toward zero
    f = np.where(np.abs(f.astype(np.float64)) > np.abs(r), np.nextafter(f, np.float32(0)), f)
    result: np.ndarray = np.where(((bits >> 23) & 0xFF) == 0, np.float32(-np.inf), f).astype(
        np.float32
    )
    return result


def _hw_exp2(y: np.ndarray) -> np.ndarray:
    pos, neg = _hw_table("ex2-pos"), _hw_table("ex2-neg")
    v = np.asarray(y, np.float32).astype(np.float64)
    a = np.abs(v)
    k = np.floor(a)
    j = np.floor((a - k) * 2.0**23).astype(np.int64)
    result: np.ndarray = np.where(
        v >= 0, pos[j].astype(np.float64) * 2.0**k, neg[j].astype(np.float64) * 2.0**-k
    ).astype(np.float32)
    return result


def srgb_encode(values: np.ndarray) -> np.ndarray:
    """The sRGB encode of a linear colour value (probe P5, decision 091), float32:
    exponent 0.41666 through the GPU's exp2 and log2, its last step fused."""
    f32 = np.float32
    x = np.asarray(values, f32)
    wide = np.asarray(x, np.float64)
    power = float(f32(0.41666)) * np.asarray(_hw_log2(np.maximum(x, f32(1e-30))), np.float64)
    t = np.asarray(_hw_exp2(power.astype(f32)), np.float64)
    encoded: np.ndarray = np.where(
        x <= f32(0.0031308),
        (float(f32(12.92)) * wide).astype(f32),
        (float(f32(1.055)) * t + float(f32(-0.055))).astype(f32),
    )
    return encoded


def srgb16(values: np.ndarray) -> np.ndarray:
    """The 16-bit export of a linear colour value (probe P5, decision 091): the sRGB
    encode (`srgb_encode`), then the 16-bit write rule."""
    return write16(srgb_encode(values))


def evaluate_files(
    exe: Path, spec: dict[str, Any], config: dict[str, Any], workdir: Path
) -> dict[str, np.ndarray]:
    """`uzp-export-tests files`: relativePath -> values (height, width, channels) of every planned
    file."""
    rasters, errors = evaluate_files_or_errors(exe, spec, config, workdir)
    assert not errors, errors
    return rasters


def evaluate_files_or_errors(
    exe: Path, spec: dict[str, Any], config: dict[str, Any], workdir: Path
) -> tuple[dict[str, np.ndarray], dict[str, str]]:
    """`uzp-export-tests files`: the planned files evaluated (relativePath -> values) and those
    whose evaluation failed (relativePath -> reason)."""
    workdir.mkdir(parents=True, exist_ok=True)
    (workdir / "spec.json").write_text(json.dumps(spec), encoding="utf-8")
    (workdir / "config.json").write_text(json.dumps(config), encoding="utf-8")
    out = workdir / "out"
    proc = subprocess.run(
        [
            str(exe),
            "files",
            str(TEMPLATES_DIR),
            str(workdir / "spec.json"),
            str(workdir / "config.json"),
            str(out),
        ],
        capture_output=True,
        text=True,
        encoding="utf-8",
        timeout=1200,
        check=False,
    )
    assert proc.returncode == 0, proc.stdout + proc.stderr
    index = json.loads((out / "index.json").read_text(encoding="utf-8"))
    rasters = {}
    errors = {}
    for f in index["files"]:
        if "error" in f:
            errors[f["relativePath"]] = str(f["error"])
            continue
        values = np.fromfile(out / f["raw"], dtype=np.float32)
        rasters[f["relativePath"]] = values.reshape(f["height"], f["width"], f["channels"])
    return rasters, errors


def _f32(value: float) -> float:
    return float(np.float32(value))


def srgb_to_working(value: float) -> float:
    """A uniform colour component in the sRGB space as the working value every path stores on a
    colour-managed channel (`evaluator::ReferenceLegacySrgbDecode` through `python::WorkingColour`,
    decisions 214 and 240), an independent mirror of it:
    float32 operands, products with the float32 reciprocals 1.0f / 12.92f and 1.0f / 1.055f, the
    power rounded once to float32."""
    x = _f32(value)
    if x <= _f32(0.04045):
        return _f32(x * _f32(1.0 / _f32(12.92)))
    base = _f32(_f32(x + _f32(0.055)) * _f32(1.0 / _f32(1.055)))
    return _f32(base ** _f32(2.4))


OCIO_CONFIG_SHA256 = "15059d4b4e52893863f2063dfccb3902d182b522ad233564db32a5e30a43b7f4"
