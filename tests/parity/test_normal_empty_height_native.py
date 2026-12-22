"""Decision 245 section 2's native prediction receipt
(`tools/parity/tier0_semantics/normal_empty_height_native.py`), with a fake runner that writes
authored files the way `export-diagnostic` does (CPU only, no native executable).

- produce writes the spec, the configurations, the five outputs and an exclusive partial receipt;
  the refused run comes first and writes nothing; existing evidence, a refused run that writes,
  and a source that changes during the runs are refused;
- complete binds the executable, both freeze records of the actual inventory (aggregate and count
  recomputed, full maps equal) and exactly one uzp-export-tests artifact, and writes a new final
  receipt; verify refuses the partial one and every tampered join.
"""

from __future__ import annotations

import hashlib
import json
from collections.abc import Callable
from pathlib import Path
from typing import Any

import numpy as np
import pytest

from tests.export.test_export_encoders import TEMPLATES
from tools.parity.feasibility import png
from tools.parity.tier0_semantics import normal_empty_height_native as native
from tools.parity.tier0_semantics import normal_empty_height_prediction as p

SIZE = p.SIZE


def refusal(relative: str, name: str, cause: tuple[str, str]) -> str:
    return (
        f'export: uzp_sphere map "$textureSet_{name}" ({relative}): {cause[0]} (owner, {cause[1]})'
    )


def write_exr(path: Path, planes: dict[str, np.ndarray]) -> None:
    import OpenEXR

    header = {"compression": OpenEXR.NO_COMPRESSION, "type": OpenEXR.scanlineimage}
    OpenEXR.File(header, {k: np.ascontiguousarray(v) for k, v in planes.items()}).write(str(path))


def fake_runner(write_on_refusal: bool = False) -> Callable[[list[str]], str]:
    """`export-diagnostic` as it prints and writes, from the configuration it is given."""

    def run(argv: list[str]) -> str:
        assert argv[1] == "export-diagnostic"
        cfg = json.loads(Path(argv[4]).read_text(encoding="utf-8"))
        out = Path(cfg["exportPath"])
        parameters = cfg["exportParameters"][0]["parameters"]
        names = [
            m["fileName"].removeprefix("$textureSet_") for m in cfg["exportPresets"][0]["maps"]
        ]
        ext = parameters["fileFormat"]
        if parameters["paddingAlgorithm"] == "passthrough":
            if write_on_refusal:
                write_exr(out / "uzp_sphere_n.exr", {"R": np.zeros((SIZE, SIZE), np.float32)})
            message = refusal("uzp_sphere_n.exr", "n", p.PASSTHROUGH_CAUSE)
            return json.dumps({"error": "NotYetSupported", "message": message}) + "\n"
        written = []
        for name in names:
            relative = f"uzp_sphere_{name}.{ext}"
            if ext == "png":
                codes = np.full((SIZE, SIZE, 3), 32768, np.int64)
                (out / relative).write_bytes(png.encode(codes, 16))
            elif name == "h":
                write_exr(out / relative, {"Y": np.zeros((SIZE, SIZE), np.float32)})
            else:
                write_exr(
                    out / relative, {c: np.full((SIZE, SIZE), 0.5, np.float32) for c in "RGB"}
                )
            written.append(
                {
                    "relativePath": relative,
                    "path": (out / relative).as_posix(),
                    "bypassed": [refusal(relative, name, c) for c in p.BYPASSED[name]],
                    "undecided": 0,
                }
            )
        return json.dumps({"written": written}) + "\n"

    return run


def closure_files(tmp: Path, artifact: str = native.ARTIFACT) -> tuple[Path, Path, Path]:
    inventory = tmp / "inventory.txt"
    inventory.write_text(f"artifact {artifact} exe {'a' * 64}\nroot src\ninput src/a.c\n", "utf-8")
    inventory_sha = hashlib.sha256(inventory.read_bytes()).hexdigest()
    files = {"build.zig": "c" * 64, "src/a.c": "b" * 64}
    lines = "".join(f"{k}\0{files[k]}\n" for k in sorted(files))
    record = {
        "inventory_sha256": inventory_sha,
        "aggregate": hashlib.sha256(lines.encode()).hexdigest(),
        "count": len(files),
        "files": files,
    }
    before, after = tmp / "before.json", tmp / "after.json"
    for path in (before, after):
        path.write_text(json.dumps(record), encoding="utf-8")
    return inventory, before, after


BUILD = {"command": ["zig", "build", "export-tests", "-j4"], "returncode": 0}


def produced(tmp: Path) -> tuple[Path, Path, Path]:
    out = tmp / "out"
    out.mkdir()
    exe = tmp / "uzp-export-tests.exe"
    exe.write_bytes(b"exe")
    return native.produce(exe, TEMPLATES, out, fake_runner()), exe, out


def test_produce_complete_and_verify(tmp_path: Path) -> None:
    partial, exe, out = produced(tmp_path)
    receipt = json.loads(partial.read_text(encoding="utf-8"))
    assert receipt["complete"] is False and receipt["conformant"] is False
    assert list(receipt["runs"]) == list(native.ORDER)
    assert set(receipt["outputs"]) == set(native.OUTPUTS)
    with pytest.raises(ValueError):
        native.verify_receipt(partial, out)
    final = native.complete(partial, exe, *closure_files(tmp_path), BUILD)
    assert final.name == native.FINAL_FILE and partial.is_file()
    verified = native.verify_receipt(final, out)
    assert verified["receipt"]["closure"]["artifact_digest"] == "a" * 64
    assert verified["receipt"]["build"]["exe_sha256"] == hashlib.sha256(b"exe").hexdigest()
    words = verified["words"]
    assert set(words) == set(native.OUTPUTS)
    assert not np.any(words["uzp_sphere_h.exr"]["Y"])
    assert words["uzp_sphere_n.exr"]["R"][0, 0] == np.float32(0.5).view(np.uint32)
    assert words["uzp_sphere_n.png"].shape == (SIZE, SIZE, 3)


def test_existing_evidence_is_never_overwritten(tmp_path: Path) -> None:
    out = tmp_path / "out"
    out.mkdir()
    (out / "uzp_sphere_n.exr").write_bytes(b"earlier evidence")
    exe = tmp_path / "exe"
    exe.write_bytes(b"exe")
    with pytest.raises(ValueError):
        native.produce(exe, TEMPLATES, out, fake_runner())
    assert (out / "uzp_sphere_n.exr").read_bytes() == b"earlier evidence"
    assert not (out / native.SPEC_FILE).exists()


def test_a_refused_run_that_writes_is_refused(tmp_path: Path) -> None:
    out = tmp_path / "out"
    out.mkdir()
    exe = tmp_path / "exe"
    exe.write_bytes(b"exe")
    with pytest.raises(ValueError):
        native.produce(exe, TEMPLATES, out, fake_runner(write_on_refusal=True))


def test_a_source_changed_during_the_runs_is_refused(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    calls: list[int] = []
    real = native.source_pins

    def pins(templates: Path) -> dict[str, str]:
        calls.append(1)
        found = real(templates)
        return found if len(calls) == 1 else {**found, "tools/parity/coverage.py": "0" * 64}

    monkeypatch.setattr(native, "source_pins", pins)
    with pytest.raises(ValueError):
        produced(tmp_path)


def edit_json(path: Path, change: Callable[[dict[str, Any]], None]) -> None:
    document = json.loads(path.read_text(encoding="utf-8"))
    change(document)
    path.write_text(json.dumps(document), encoding="utf-8")


@pytest.mark.parametrize(
    "case", ["exe", "inventory", "maps", "aggregate", "artifact", "returncode", "twice"]
)
def test_complete_refuses_a_wrong_closure_or_build(tmp_path: Path, case: str) -> None:
    partial, exe, _ = produced(tmp_path)
    inventory, before, after = closure_files(
        tmp_path, "uzp-other-tests" if case == "artifact" else native.ARTIFACT
    )
    build = dict(BUILD)
    if case == "exe":
        exe.write_bytes(b"another exe")
    elif case == "inventory":
        edit_json(before, lambda r: r.update(inventory_sha256="d" * 64))
    elif case == "maps":
        edit_json(after, lambda r: r["files"].update({"src/a.c": "e" * 64}))
    elif case == "aggregate":
        edit_json(before, lambda r: r.update(aggregate="f" * 64))
    elif case == "returncode":
        build["returncode"] = 1
    elif case == "twice":
        native.complete(partial, exe, inventory, before, after, build)
    with pytest.raises((ValueError, FileExistsError)):
        native.complete(partial, exe, inventory, before, after, build)


@pytest.mark.parametrize("case", ["output", "raw", "spec", "closure", "field", "mask"])
def test_verify_refuses_a_tampered_join(tmp_path: Path, case: str) -> None:
    partial, exe, out = produced(tmp_path)
    inventory, before, after = closure_files(tmp_path)
    final = native.complete(partial, exe, inventory, before, after, BUILD)
    if case == "output":
        data = bytearray((out / "uzp_sphere_normal.exr").read_bytes())
        data[-1] ^= 1
        (out / "uzp_sphere_normal.exr").write_bytes(bytes(data))
    elif case == "raw":
        edit_json(
            final, lambda r: r["runs"]["exr32-infinite"]["raw"]["written"][0].update(undecided=5)
        )
    elif case == "spec":
        edit_json(out / native.SPEC_FILE, lambda s: s.update(name="other"))
    elif case == "closure":
        edit_json(after, lambda r: r["files"].update({"src/a.c": "e" * 64}))
    elif case == "field":
        edit_json(final, lambda r: r.update(note="x"))
    else:
        edit_json(final, lambda r: r["mask"]["edge"].update(count=1))
    with pytest.raises(ValueError):
        native.verify_receipt(final, out)
