"""Decision 245 section 2's native prediction: produce, complete and verify its receipt.

`produce` runs `uzp-export-tests export-diagnostic` (through an injectable runner) on the closed
spec and the three configurations of `normal_empty_height_prediction`, writing flat into one
existing directory that must hold none of its files yet (nothing is overwritten). It pins the
executable, the templates, the request, the source of the generator and mask helpers, the
inputs, the spec and configuration files before and after the runs and refuses a change. The
refused `passthrough` run comes first and must leave no output file; then the two `infinite`
runs write the five outputs. Each printed result is kept raw beside its validated report, and
each output is pinned by SHA-256, size and the SHA-256 of its decoded little-endian float32
words or uint16 codes. The partial receipt is written exclusively and is not admissible.

`complete` adds the native input closure: the executable must be the one produced, both
`tools.native_input_coverage freeze` records (before the build, after the runs) must name the
actual inventory by SHA-256, their aggregate and count are recomputed from their files and their
full maps must be equal, and exactly one `uzp-export-tests` artifact digest is read from the
inventory. That digest identifies the native inputs, not the executable: the build command, its
result and the executable's SHA-256 are kept beside it, with no claimed cryptographic binding.
The final receipt goes to a new file; the partial one stays as evidence.

`verify_receipt` repeats every join from the files and returns the decoded words the gate reads.
Every receipt is marked nonconformant. Nothing here admits, scores or lifts a guard.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
from collections.abc import Callable
from pathlib import Path
from typing import Any

import numpy as np
import numpy.typing as npt

from tools.native_input_coverage import artifact_blocks
from tools.parity.recorder.job import canonical_json
from tools.parity.schemas import REPO_ROOT
from tools.parity.tier0_semantics import normal_empty_height as request
from tools.parity.tier0_semantics import normal_empty_height_mask as mask
from tools.parity.tier0_semantics import normal_empty_height_prediction as p

SCHEMA = "uzpainter/parity/d245-native-prediction/1"
ARTIFACT = "uzp-export-tests"
SPEC_FILE = "d245-native-spec.json"
PARTIAL_FILE = "d245-native-prediction-partial.json"
FINAL_FILE = "d245-native-prediction.json"
ORDER = (p.REFUSED_RUN, "exr32-infinite", "png16-infinite")
# relativePath -> (run, EXR channels, or None for the PNG codes).
OUTPUTS: dict[str, tuple[str, tuple[str, ...] | None]] = {
    "uzp_sphere_n.exr": ("exr32-infinite", ("R", "G", "B")),
    "uzp_sphere_h.exr": ("exr32-infinite", ("Y",)),
    "uzp_sphere_normal.exr": ("exr32-infinite", ("R", "G", "B")),
    "uzp_sphere_normal_base.exr": ("exr32-infinite", ("R", "G", "B")),
    "uzp_sphere_n.png": ("png16-infinite", None),
}
# The source whose bytes decide the prediction's inputs, pinned before and after the runs.
SOURCES = (
    "tools/parity/tier0_semantics/normal_empty_height.py",
    "tools/parity/tier0_semantics/normal_empty_height_prediction.py",
    "tools/parity/tier0_semantics/normal_empty_height_mask.py",
    "tools/parity/tier0_semantics/normal_empty_height_native.py",
    "tools/parity/coverage.py",
)
PARTIAL_KEYS = frozenset(
    {
        "schema",
        "conformant",
        "complete",
        "request",
        "inputs",
        "mask",
        "sources",
        "templates_dir",
        "executable_sha256",
        "spec_sha256",
        "configs_sha256",
        "out_dir",
        "runs",
        "outputs",
    }
)
FINAL_KEYS = PARTIAL_KEYS | {"closure", "build"}

Runner = Callable[[list[str]], str]


def require(ok: bool, message: str) -> None:
    if not ok:
        raise ValueError(message)


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path) -> str:
    return sha256(path.read_bytes())


def little(array: npt.NDArray[Any]) -> str:
    """SHA-256 of the C-order little-endian bytes of `array`."""
    return sha256(np.ascontiguousarray(array, dtype=array.dtype.newbyteorder("<")).tobytes())


def config_file(run: str) -> str:
    return f"d245-native-{run}.json"


def run_subprocess(argv: list[str]) -> str:
    """The real runner: the printed line of one `uzp-export-tests` call (it exits 0 on errors)."""
    proc = subprocess.run(
        argv, capture_output=True, text=True, encoding="utf-8", timeout=1800, check=False
    )
    require(proc.returncode == 0, f"{argv[1]} exited {proc.returncode}: {proc.stderr}")
    return proc.stdout


def request_pins() -> dict[str, str]:
    manifest = request.request()
    return {
        "canonical_sha256": sha256(canonical_json(manifest)),
        "sequence_sha256": sha256(canonical_json(manifest["instruction_sequence"])),
    }


def mask_pins() -> dict[str, dict[str, Any]]:
    classes = mask.frozen_classes()
    return {
        name: {"count": int(classes.get(name).sum()), "sha256": mask.digest(classes.get(name))}
        for name in mask.COUNTS
    }


def source_pins(templates: Path) -> dict[str, str]:
    """SHA-256 of every file that decides the prediction's inputs."""
    pins = {path: sha256_file(REPO_ROOT / path) for path in SOURCES}
    pins[request.request_path().relative_to(REPO_ROOT).as_posix()] = sha256_file(
        request.request_path()
    )
    for name in p.INPUT_SHA256:
        pins[f"input:{name}"] = p.sha256_file(p.input_path(name))
    for path in sorted(templates.rglob("*.json")):
        pins[f"template:{path.relative_to(templates).as_posix()}"] = sha256_file(path)
    return pins


def decoded(out_dir: Path, relative: str) -> tuple[dict[str, str], Any]:
    """The decoded digests of one output and its words (EXR) or codes (PNG)."""
    _, channels = OUTPUTS[relative]
    path = out_dir / relative
    if channels is None:
        codes = p.png16_rgb(path)
        return {"codes": little(codes)}, codes
    words = p.exr_words(path, channels)
    return {name: little(words[name]) for name in channels}, words


def printed(stdout: str) -> Any:
    lines = [line for line in stdout.splitlines() if line.strip()]
    require(len(lines) == 1, "the runner printed one result line")
    return json.loads(lines[0])


def produce(exe: Path, templates: Path, out_dir: Path, run: Runner = run_subprocess) -> Path:
    """Run the prediction into `out_dir` and write the partial receipt there; returns its path."""
    require(out_dir.is_dir(), "the output directory must already exist")
    planned = [SPEC_FILE, PARTIAL_FILE, FINAL_FILE, *map(config_file, p.RUNS), *OUTPUTS]
    require(not any((out_dir / name).exists() for name in planned), "evidence already present")
    before = source_pins(templates)
    exe_sha = sha256_file(exe)
    spec_path = out_dir / SPEC_FILE
    with spec_path.open("x", encoding="utf-8", newline="\n") as stream:
        stream.write(json.dumps(p.spec(), indent=2) + "\n")
    configs: dict[str, str] = {}
    for name in p.RUNS:
        path = out_dir / config_file(name)
        with path.open("x", encoding="utf-8", newline="\n") as stream:
            stream.write(json.dumps(p.config(name, out_dir), indent=2) + "\n")
        configs[name] = sha256_file(path)
    runs: dict[str, Any] = {}
    for name in ORDER:
        argv = [str(exe), "export-diagnostic", str(templates), str(spec_path)]
        raw = printed(run([*argv, str(out_dir / config_file(name))]))
        runs[name] = {"raw": raw, "report": p.validate_result(name, raw, out_dir)}
        if name == p.REFUSED_RUN:
            require(
                not any((out_dir / o).exists() for o in OUTPUTS), "the refused run wrote a file"
            )
    require(all((out_dir / o).is_file() for o in OUTPUTS), "the five outputs")
    outputs = {}
    for relative in OUTPUTS:
        data = (out_dir / relative).read_bytes()
        digests, _ = decoded(out_dir, relative)
        outputs[relative] = {"sha256": sha256(data), "size": len(data), "decoded": digests}
    require(source_pins(templates) == before, "a pinned source changed during the runs")
    require(sha256_file(exe) == exe_sha, "the executable changed during the runs")
    receipt = {
        "schema": SCHEMA,
        "conformant": False,
        "complete": False,
        "request": request_pins(),
        "inputs": dict(p.INPUT_SHA256),
        "mask": mask_pins(),
        "sources": before,
        "templates_dir": templates.as_posix(),
        "executable_sha256": exe_sha,
        "spec_sha256": sha256_file(spec_path),
        "configs_sha256": configs,
        "out_dir": out_dir.as_posix(),
        "runs": runs,
        "outputs": outputs,
    }
    path = out_dir / PARTIAL_FILE
    with path.open("x", encoding="utf-8", newline="\n") as stream:
        stream.write(json.dumps(receipt, indent=2) + "\n")
    return path


def freeze_pins(record_path: Path, inventory_sha256: str) -> dict[str, Any]:
    """One `native_input_coverage freeze` record, its aggregate and count recomputed."""
    record = json.loads(record_path.read_text(encoding="utf-8"))
    require(
        type(record) is dict
        and set(record) == {"inventory_sha256", "aggregate", "count", "files"}
        and record["inventory_sha256"] == inventory_sha256
        and type(record["files"]) is dict,
        f"{record_path.name}: freeze record of this inventory",
    )
    files = record["files"]
    lines = "".join(f"{path}\0{files[path]}\n" for path in sorted(files))
    require(
        record["aggregate"] == sha256(lines.encode()) and record["count"] == len(files),
        f"{record_path.name}: aggregate or count",
    )
    return {
        "path": record_path.as_posix(),
        "sha256": sha256_file(record_path),
        "aggregate": record["aggregate"],
        "count": record["count"],
        "files": files,
    }


def closure_pins(inventory: Path, before: Path, after: Path) -> dict[str, Any]:
    inventory_sha = sha256_file(inventory)
    first, last = freeze_pins(before, inventory_sha), freeze_pins(after, inventory_sha)
    require(first["files"] == last["files"], "the native input closure changed")
    digests = [digest for name, digest, _, _ in artifact_blocks(inventory) if name == ARTIFACT]
    require(len(digests) == 1, f"exactly one {ARTIFACT} artifact in the inventory")
    return {
        "inventory": {"path": inventory.as_posix(), "sha256": inventory_sha},
        "artifact": ARTIFACT,
        "artifact_digest": digests[0],
        "before": {k: v for k, v in first.items() if k != "files"},
        "after": {k: v for k, v in last.items() if k != "files"},
        "files_sha256": sha256(canonical_json(first["files"])),
    }


def complete(
    partial: Path,
    exe: Path,
    inventory: Path,
    before: Path,
    after: Path,
    build: dict[str, Any],
) -> Path:
    """Write the final receipt beside `partial`; returns its path."""
    receipt = json.loads(partial.read_text(encoding="utf-8"))
    require(
        set(receipt) == PARTIAL_KEYS
        and receipt["schema"] == SCHEMA
        and receipt["complete"] is False,
        "a partial receipt",
    )
    require(sha256_file(exe) == receipt["executable_sha256"], "not the executable that ran")
    require(
        set(build) == {"command", "returncode"}
        and type(build["command"]) is list
        and all(type(a) is str for a in build["command"])
        and build["returncode"] == 0,
        "the build command and its result",
    )
    final = {
        **receipt,
        "complete": True,
        "closure": closure_pins(inventory, before, after),
        "build": {**build, "exe_sha256": receipt["executable_sha256"]},
    }
    path = partial.parent / FINAL_FILE
    with path.open("x", encoding="utf-8", newline="\n") as stream:
        stream.write(json.dumps(final, indent=2) + "\n")
    return path


def verify_receipt(receipt_path: Path, out_dir: Path) -> dict[str, Any]:
    """Every join of a final receipt repeated from the files; returns the receipt and the words
    or codes of the five outputs, keyed by relativePath."""
    receipt = json.loads(receipt_path.read_text(encoding="utf-8"))
    require(type(receipt) is dict and set(receipt) == FINAL_KEYS, "receipt fields")
    require(receipt["schema"] == SCHEMA, "receipt schema")
    require(receipt["conformant"] is False and receipt["complete"] is True, "final receipt")
    require(receipt["out_dir"] == out_dir.as_posix(), "output directory")
    require(receipt["request"] == request_pins(), "request pins")
    require(receipt["inputs"] == p.INPUT_SHA256, "input pins")
    require(receipt["mask"] == mask_pins(), "mask pins")
    templates = Path(receipt["templates_dir"])
    require(receipt["sources"] == source_pins(templates), "source pins")
    spec_path = out_dir / SPEC_FILE
    require(
        sha256_file(spec_path) == receipt["spec_sha256"]
        and json.loads(spec_path.read_text(encoding="utf-8")) == p.spec(),
        "spec file",
    )
    require(set(receipt["configs_sha256"]) == set(p.RUNS), "configuration files")
    for name, digest in receipt["configs_sha256"].items():
        path = out_dir / config_file(name)
        require(
            sha256_file(path) == digest
            and json.loads(path.read_text(encoding="utf-8")) == p.config(name, out_dir),
            f"configuration of {name}",
        )
    require(list(receipt["runs"]) == list(ORDER), "run order")
    for name, entry in receipt["runs"].items():
        require(
            set(entry) == {"raw", "report"}
            and p.validate_result(name, entry["raw"], out_dir) == entry["report"],
            f"report of {name}",
        )
    closure = receipt["closure"]
    inventory = Path(closure["inventory"]["path"])
    again = closure_pins(inventory, Path(closure["before"]["path"]), Path(closure["after"]["path"]))
    require(again == closure, "native input closure")
    build = receipt["build"]
    require(
        set(build) == {"command", "returncode", "exe_sha256"}
        and build["returncode"] == 0
        and build["exe_sha256"] == receipt["executable_sha256"],
        "build record",
    )
    require(set(receipt["outputs"]) == set(OUTPUTS), "the five outputs")
    words: dict[str, Any] = {}
    for relative, pins in receipt["outputs"].items():
        data = (out_dir / relative).read_bytes()
        require(sha256(data) == pins["sha256"] and len(data) == pins["size"], f"{relative} bytes")
        digests, values = decoded(out_dir, relative)
        require(digests == pins["decoded"], f"{relative} decoded digests")
        words[relative] = values
    return {"receipt": receipt, "words": words}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    done = sub.add_parser("complete", help="write the final receipt beside a partial one")
    done.add_argument("partial", type=Path)
    done.add_argument("--exe", type=Path, required=True)
    done.add_argument("--inventory", type=Path, required=True)
    done.add_argument("--before", type=Path, required=True)
    done.add_argument("--after", type=Path, required=True)
    done.add_argument("--build-command", required=True, help="the build's argv as a JSON list")
    done.add_argument("--build-returncode", type=int, required=True)
    check = sub.add_parser("verify", help="repeat every join of a final receipt")
    check.add_argument("receipt", type=Path)
    args = parser.parse_args()
    if args.command == "complete":
        build = {"command": json.loads(args.build_command), "returncode": args.build_returncode}
        print(complete(args.partial, args.exe, args.inventory, args.before, args.after, build))
    else:
        verified = verify_receipt(args.receipt, args.receipt.parent)
        print(f"verified: {len(verified['words'])} outputs, nonconformant")


if __name__ == "__main__":
    main()
