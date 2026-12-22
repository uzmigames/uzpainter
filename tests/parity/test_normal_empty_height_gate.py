"""Decision 245 section 2's offline qualification gate
(`tools/parity/tier0_semantics/normal_empty_height_gate.py`), on synthetic records, blobs and
native predictions only: every outcome of the freeze note's table, the colour domain's refusal to
compare, the void rules, and Painter's non-finite Height kept as an observation. No Painter, no
store, no native executable."""

from __future__ import annotations

import copy
import hashlib
import json
from collections.abc import Callable
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

import numpy as np
import numpy.typing as npt
import pytest

from tools.parity.feasibility import png
from tools.parity.recorder import vocabulary as ps
from tools.parity.recorder.environment import ENVIRONMENT_KIND, ENVIRONMENT_RECORD_ID
from tools.parity.recorder.job import canonical_json
from tools.parity.recorder.output import GOLDEN_RECORD_ID, private_record_refs
from tools.parity.recorder.probes import GET_NODE_BY_UID, ProbeJob, probe_job_from_manifest
from tools.parity.tier0_semantics import normal_empty_height as request
from tools.parity.tier0_semantics import normal_empty_height_gate as g
from tools.parity.tier0_semantics import normal_empty_height_mask as mask
from tools.parity.tier0_semantics import normal_empty_height_prediction as p
from tools.parity.tier0_semantics.ocio16_raw_readout_control import (
    PROJECT_UUID,
    RESOURCE_FROM_PROJECT,
    RESOURCE_RETRIEVE,
)

SIZE = 256
UUID = "c0ffee00-0000-4000-8000-000000000245"
SESSION = "session-245"
NAN = 0x7FC00000
DEPTHS = {"sRGB8": 8, "L8": 8, "L16F": 16, "RGB16F": 16}
Key = tuple[str, int, str]  # (recording, step, map name)
Arrays = dict[Key, npt.NDArray[Any]]


@pytest.fixture(scope="module")
def classes() -> mask.Classes:
    return mask.frozen_classes()


@pytest.fixture(scope="module")
def authored() -> dict[str, Any]:
    return request.request()


@pytest.fixture(scope="module")
def job(authored: dict[str, Any]) -> ProbeJob:
    return probe_job_from_manifest(authored)


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def digest(values: npt.NDArray[Any]) -> str:
    return sha256(np.ascontiguousarray(values, dtype=values.dtype.newbyteorder("<")).tobytes())


class Blobs:
    """Files by content in one module directory: sha256 -> path."""

    def __init__(self, root: Path) -> None:
        self.root = root
        self.paths: dict[str, Path] = {}

    def add(self, data: bytes, suffix: str) -> tuple[str, int]:
        digest_ = sha256(data)
        path = self.root / f"{digest_}{suffix}"
        if not path.exists():
            path.write_bytes(data)
        self.paths[digest_] = path
        return digest_, len(data)

    def add_png(self, codes: npt.NDArray[Any]) -> tuple[str, int]:
        return self.add(png.encode(codes.astype(np.int64), 16), ".png")

    def add_exr(self, words: npt.NDArray[np.uint32], channels: tuple[str, ...]) -> tuple[str, int]:
        import OpenEXR

        key = sha256(words.tobytes() + "".join(channels).encode())
        path = self.root / f"planes-{key}.exr"
        if not path.exists():
            planes = {
                c: np.ascontiguousarray(words[..., i]).view(np.float32)
                for i, c in enumerate(channels)
            }
            header = {"compression": OpenEXR.NO_COMPRESSION, "type": OpenEXR.scanlineimage}
            OpenEXR.File(header, planes).write(str(path))
        return self.add(path.read_bytes(), ".exr")


@pytest.fixture(scope="module")
def blobs(tmp_path_factory: pytest.TempPathFactory) -> Blobs:
    return Blobs(tmp_path_factory.mktemp("d245-gate-blobs"))


def random_words(seed: int, channels: int = 3) -> npt.NDArray[np.uint32]:
    rng = np.random.default_rng(seed)
    values = rng.random((SIZE, SIZE, channels), dtype=np.float32)
    words: npt.NDArray[np.uint32] = values.view(np.uint32)
    return words


def random_codes(seed: int) -> npt.NDArray[np.uint16]:
    rng = np.random.default_rng(seed)
    return rng.integers(0, 65536, (SIZE, SIZE, 3), dtype=np.uint16)


@dataclass(frozen=True)
class Native:
    n_exr: npt.NDArray[np.uint32]
    n_png: npt.NDArray[np.uint16]
    normal: npt.NDArray[np.uint32]
    normal_base: npt.NDArray[np.uint32]
    height: npt.NDArray[np.uint32]


@pytest.fixture(scope="module")
def native() -> Native:
    return Native(
        random_words(1),
        random_codes(2),
        random_words(3),
        random_words(4),
        np.zeros((SIZE, SIZE, 1), np.uint32),
    )


def f1() -> npt.NDArray[np.uint32]:
    codes = p.png16_rgb(p.input_path(request.MESH_MAP_INPUT))
    words: npt.NDArray[np.uint32] = (
        (codes.astype(np.float64) / 65535.0).astype(np.float32).view(np.uint32)
    )
    return words


def covered_as(
    covered: npt.NDArray[np.bool_], inside: npt.NDArray[Any], outside: npt.NDArray[Any]
) -> npt.NDArray[Any]:
    return np.where(covered[..., None], inside, outside)


def clean_arrays(job: ProbeJob, native: Native, classes: mask.Classes) -> Arrays:
    """Painter's maps under H0: covered equal to the prediction, uncovered `infinite` stable,
    uncovered `passthrough` different in r1 and r2."""
    arrays: Arrays = {}
    base = f1()
    for index, rid in enumerate(("r1", "r2")):
        for export in job.exports:
            fmt, pad = export.parameters["fileFormat"], export.parameters["paddingAlgorithm"]
            for out in export.maps:
                key = (rid, export.step, out.name)
                if out.name == g.NORMAL_MAP:
                    seed = 10 + (fmt == "png") + (20 + index * 10 if pad == "passthrough" else 0)
                    inside = native.n_png if fmt == "png" else native.n_exr
                    outside = random_codes(seed) if fmt == "png" else random_words(seed)
                    arrays[key] = covered_as(classes.covered, inside, outside)
                elif out.name == g.DOCUMENT_NORMAL:
                    arrays[key] = covered_as(classes.covered, native.normal, random_words(50))
                elif out.name == g.MESH_NORMAL:
                    arrays[key] = base
                else:
                    arrays[key] = np.zeros((SIZE, SIZE, 1), np.uint32)
    return arrays


def change(
    arrays: Arrays,
    job: ProbeJob,
    name: str,
    where: tuple[int, ...],
    *,
    fmt: str | None = None,
    pad: str | None = None,
    rid: str | None = None,
    word: int | None = None,
) -> None:
    """Change one texel of every matching copy (one changed copy each, values not reused)."""
    for export in job.exports:
        if fmt not in (None, export.parameters["fileFormat"]):
            continue
        if pad not in (None, export.parameters["paddingAlgorithm"]):
            continue
        for key in [k for k in arrays if k[1] == export.step and k[2] == name]:
            if rid not in (None, key[0]):
                continue
            values = arrays[key].copy()
            if word is not None:
                values[where] = word
            else:
                values[where] = values[where] ^ 1
            arrays[key] = values


def template_values(formats: dict[str, str] | None = None) -> dict[str, Any]:
    channels = {}
    for name, fmt, _ in p.TEMPLATE_CHANNELS:
        found = (formats or {}).get(name, fmt)
        channels[name] = {
            "format": found,
            "bit_depth": DEPTHS.get(found, 32),
            "is_color": not found.startswith("L"),
            "is_floating": found.endswith("F"),
            "label": name,
        }
    return {
        "texture_sets": {
            request.TEXTURE_SET: {"resolution": [SIZE, SIZE], "stacks": {"": channels}}
        }
    }


def identities() -> dict[str, dict[str, str]]:
    return {
        name: {
            "context": "project0",
            "name": name,
            "version": hashlib.sha1(p.input_path(name).read_bytes()).hexdigest(),
        }
        for name in (request.FILL_INPUT, request.MESH_MAP_INPUT)
    }


def readback(step: Any, value: Any) -> dict[str, Any]:
    return {
        "output_id": step.output_id,
        "kind": "api_readback",
        "call": step.call,
        "args": step.args,
        "value": value,
    }


def recording(
    job: ProbeJob,
    rid: str,
    condition: str,
    maps: dict[Key, tuple[str, int]],
    colour_space: str,
) -> dict[str, Any]:
    ids = identities()
    imports = {s.step: s.args["input"] for s in job.state_steps if s.call == ps.IMPORT_RESOURCE}
    queries = {
        s.step: imports[s.args["import_step"]]
        for s in job.probe_steps
        if s.call == RESOURCE_FROM_PROJECT
    }
    fixed = request.fixed_readbacks()
    outputs: list[dict[str, Any]] = [
        {
            "output_id": "template/texture-sets",
            "kind": "template_capture",
            "subject": "texture sets, stacks and channel formats of the project",
            "values": template_values(),
        }
    ]
    if rid == "r1":
        for step in job.state_steps:
            value: Any = None
            if step.step == 2:
                value = {
                    "created_project_uuid": UUID,
                    "current_project_uuid": UUID,
                    "before": {"uid": 7, "node_type": "PaintLayer"},
                    "after_root_count": 0,
                }
            elif step.call == ps.IMPORT_RESOURCE:
                value = {"resource": ids[step.args["input"]]}
            outputs.append(readback(step, value))
    else:
        outputs.append(
            {
                "output_id": "identity/reopen",
                "kind": "api_readback",
                "call": GET_NODE_BY_UID,
                "args": {},
                "value": {"found_by": {"6": "uid"}},
            }
        )
    outputs.append(
        {
            "output_id": "identity/s6",
            "kind": "api_readback",
            "call": GET_NODE_BY_UID,
            "args": {"node_step": 6},
            "value": {"present": True, "uid_same_as_recorded": True, "uid_resolves_to_node": True},
        }
    )
    for step in job.probe_steps:
        if step.call in fixed:
            value = fixed[step.call]
        elif step.call == PROJECT_UUID:
            value = {"created_project_uuid": UUID, "current_project_uuid": UUID}
        elif step.call == RESOURCE_FROM_PROJECT:
            value = {"resource": ids[imports[step.args["import_step"]]]}
        elif step.call == RESOURCE_RETRIEVE:
            value = [{"resource": ids[queries[step.args["resource_step"]]]}]
        elif step.call == ps.GET_SOURCE:
            value = {"bitmap": {"resource": ids[request.FILL_INPUT]}, "color_space": colour_space}
        else:
            value = {"resource": ids[request.MESH_MAP_INPUT]}
        outputs.append(readback(step, value))
    for export in job.exports:
        fmt = export.parameters["fileFormat"]
        for out in export.maps:
            digest_, size = maps[(rid, export.step, out.name)]
            outputs.append(
                {
                    "output_id": f"{request.TEXTURE_SET}/{out.stem}/step{export.step}",
                    "kind": "exported_map",
                    "texture_set": request.TEXTURE_SET,
                    "map": out.name,
                    "blob": {
                        "sha256": digest_,
                        "size_bytes": size,
                        "media_type": "image/png" if fmt == "png" else "image/x-exr",
                    },
                    "storage_format": {
                        "container": fmt,
                        "sample_type": "uint" if fmt == "png" else "float",
                        "bits_per_channel": 16 if fmt == "png" else 32,
                        "channels": len(out.channels),
                        "encoding": "linear",
                    },
                    "export_settings": {
                        **export.parameters,
                        "step": export.step,
                        "map_type": out.map_type,
                        "map_channels": out.channels,
                        "encoding_basis": "file",
                    },
                }
            )
    return {
        "recording_id": rid,
        "condition": condition,
        "session_id": SESSION,
        "recorded_at": "2026-11-03T00:00:00+00:00",
        "outputs": outputs,
    }


def prediction(native: Native, authored: dict[str, Any]) -> g.NativePrediction:
    words: dict[str, Any] = {
        "uzp_sphere_n.exr": {c: native.n_exr[..., i].copy() for i, c in enumerate("RGB")},
        "uzp_sphere_normal.exr": {c: native.normal[..., i].copy() for i, c in enumerate("RGB")},
        "uzp_sphere_normal_base.exr": {
            c: native.normal_base[..., i].copy() for i, c in enumerate("RGB")
        },
        "uzp_sphere_h.exr": {"Y": native.height[..., 0].copy()},
        "uzp_sphere_n.png": native.n_png.copy(),
    }
    outputs = {
        relative: {
            "sha256": "5" * 64,
            "size": 1,
            "decoded": (
                {"codes": digest(value)}
                if relative.endswith(".png")
                else {c: digest(plane) for c, plane in value.items()}
            ),
        }
        for relative, value in words.items()
    }
    receipt = {
        "schema": "uzpainter/parity/d245-native-prediction/1",
        "conformant": False,
        "complete": True,
        "request": {
            "canonical_sha256": sha256(canonical_json(authored)),
            "sequence_sha256": sha256(canonical_json(authored["instruction_sequence"])),
        },
        "inputs": dict(p.INPUT_SHA256),
        "mask": {n: {"count": c, "sha256": mask.DIGESTS[n]} for n, c in mask.COUNTS.items()},
        "native": {
            "executable_sha256": "0" * 64,
            "artifact": "uzp-export-tests",
            "closure": {
                "inventory_sha256": "1" * 64,
                "artifact_digest": "2" * 64,
                "before_aggregate": "3" * 64,
                "after_aggregate": "3" * 64,
            },
        },
        "templates": {"default.json": "4" * 64},
        "spec_sha256": "6" * 64,
        "configs_sha256": {run: "7" * 64 for run in p.RUNS},
        "out_dir": "native-out",
        "runs": {},
        "outputs": outputs,
    }
    return {"receipt": receipt, "words": words}


@dataclass
class Built:
    manifest: dict[str, Any]
    record: dict[str, Any]
    record_bytes: bytes
    paths: dict[str, Path]
    prediction: g.NativePrediction
    reads: list[str] = field(default_factory=list)

    def read_record(
        self, manifest: dict[str, Any], authored: dict[str, Any]
    ) -> tuple[dict[str, Any], bytes]:
        self.reads.append(GOLDEN_RECORD_ID)
        return self.record, self.record_bytes

    def read_blob(self, ref: dict[str, Any]) -> Path:
        self.reads.append(ref["record_id"])
        return self.paths[ref["sha256"]]

    def respoil(self, mutate: Callable[[dict[str, Any]], None]) -> None:
        """Change the record after its references were taken; the golden ref follows it."""
        mutate(self.record)
        self.record_bytes = json.dumps(self.record).encode()
        for ref in self.manifest["private_records"]:
            if ref["record_id"] == GOLDEN_RECORD_ID:
                ref["sha256"] = sha256(self.record_bytes)
                ref["size_bytes"] = len(self.record_bytes)

    def run(self, classes: mask.Classes) -> dict[str, Any]:
        return g.gate_seam(
            self.manifest,
            self.read_record,
            self.read_blob,
            self.prediction,
            classes,
        )


def build(
    job: ProbeJob,
    authored: dict[str, Any],
    native: Native,
    blobs: Blobs,
    arrays: Arrays,
    colour_space: str = p.SOURCE_COLOR_SPACE,
) -> Built:
    maps: dict[Key, tuple[str, int]] = {}
    for key, values in arrays.items():
        if values.dtype == np.uint16:
            maps[key] = blobs.add_png(values)
        else:
            maps[key] = blobs.add_exr(values, g.GREY if values.shape[-1] == 1 else g.RGB)
    record = {
        "golden_id": authored["golden_id"],
        "tier": "0",
        "recordings": [
            recording(job, rid, condition, maps, colour_space) for rid, condition in g.RECORDINGS
        ],
    }
    record_bytes = json.dumps(record).encode()
    sizes = {digest_: size for digest_, size in maps.values()}
    environment = {
        "record_id": ENVIRONMENT_RECORD_ID,
        "kind": ENVIRONMENT_KIND,
        "sha256": sha256(b"environment"),
        "size_bytes": len(b"environment"),
    }
    refs = [*private_record_refs(record_bytes, record, sizes), environment]
    manifest = {**copy.deepcopy(authored), "private_records": refs}
    return Built(manifest, record, record_bytes, dict(blobs.paths), prediction(native, authored))


def first(where: npt.NDArray[np.bool_]) -> tuple[int, int]:
    y, x = np.argwhere(where)[0]
    return int(y), int(x)


def plain(value: Any) -> None:
    """Counts and outcomes only: no array, no float."""
    if isinstance(value, dict):
        for item in value.values():
            plain(item)
    elif isinstance(value, list):
        for item in value:
            plain(item)
    else:
        assert value is None or type(value) in (str, int, bool), type(value)


@pytest.fixture
def clean(job: ProbeJob, native: Native, classes: mask.Classes) -> Arrays:
    return clean_arrays(job, native, classes)


Setup = tuple[ProbeJob, dict[str, Any], Native, Blobs, mask.Classes]


@pytest.fixture
def setup(
    job: ProbeJob, authored: dict[str, Any], native: Native, blobs: Blobs, classes: mask.Classes
) -> Setup:
    return job, authored, native, blobs, classes


# -- Outcomes -----------------------------------------------------------------------------


def test_consistent_with_h0(setup: Setup, clean: Arrays) -> None:
    job, authored, native, blobs, classes = setup
    built = build(job, authored, native, blobs, clean)
    report = built.run(classes)
    plain(report)
    assert report["outcomes"] == [g.CONSISTENT]
    assert report["conformant"] is False and report["admitted"] is False
    assert report["guards_lifted"] is False and report["tolerance"] is None
    assert report["references"] == 30 and report["maps"] == 28
    assert report["observation_only"] is False
    assert report["h0_infinite"] == {f: {"interior": 0, "edge": 0} for f in ("exr", "png")}
    assert report["controls"]["documentMap/normal"]["covered_differing"] == [0, 0, 0, 0]
    assert report["controls"]["meshMap/normal_base"]["covered_differing"] == [0, 0, 0, 0]
    passthrough = report["uncovered_passthrough"]["exr-passthrough"]
    assert passthrough["repeat_r1"] == passthrough["repeat_r2"] == 0
    assert passthrough["r1_r2_first"] == mask.COUNTS["uncovered"]
    assert report["height"]["covered"][0]["positive_zero"] == mask.COUNTS["covered"]
    assert built.reads[0] == GOLDEN_RECORD_ID


def test_edge_refutes_the_complete_prediction(setup: Setup, clean: Arrays) -> None:
    job, authored, native, blobs, classes = setup
    change(clean, job, g.NORMAL_MAP, first(classes.edge), fmt="exr", pad="infinite")
    change(clean, job, g.NORMAL_MAP, first(classes.edge), fmt="exr", pad="passthrough")
    report = build(job, authored, native, blobs, clean).run(classes)
    assert report["outcomes"] == [g.EDGE_REFUTED]
    assert report["h0_infinite"]["exr"] == {"interior": 0, "edge": 1}
    assert report["h0_infinite"]["png"] == {"interior": 0, "edge": 0}


def test_interior_difference_is_void_for_the_comparison(setup: Setup, clean: Arrays) -> None:
    job, authored, native, blobs, classes = setup
    change(clean, job, g.NORMAL_MAP, first(classes.interior), fmt="png")
    change(clean, job, g.NORMAL_MAP, first(classes.edge), fmt="png")
    report = build(job, authored, native, blobs, clean).run(classes)
    assert report["outcomes"] == [g.INTERIOR_VOID]
    assert report["h0_infinite"]["png"] == {"interior": 1, "edge": 1}


def test_passthrough_difference_is_reported(setup: Setup, clean: Arrays) -> None:
    job, authored, native, blobs, classes = setup
    change(clean, job, g.NORMAL_MAP, first(classes.interior), fmt="png", pad="passthrough")
    report = build(job, authored, native, blobs, clean).run(classes)
    assert report["outcomes"] == [g.CONSISTENT, g.PASSTHROUGH_DIFFERS]
    assert report["passthrough_vs_infinite_covered"]["png"] == {
        "covered": 1,
        "interior": 1,
        "edge": 0,
    }
    assert report["passthrough_vs_prediction_covered"] == {
        "exr": {"compared": True, "covered_differing": 0},
        "png": {
            "compared": False,
            "reason": "covered passthrough differs from covered infinite",
        },
    }


def test_another_source_colour_space_is_out_of_the_prediction_domain(
    setup: Setup, clean: Arrays
) -> None:
    job, authored, native, blobs, classes = setup
    # Neither a failing document control nor unstable covered texels void it: nothing is
    # compared with the prediction, and Painter's counts are observations only.
    change(clean, job, g.DOCUMENT_NORMAL, first(classes.covered))
    change(clean, job, g.NORMAL_MAP, first(classes.covered), fmt="exr", pad="infinite", rid="r2")
    report = build(job, authored, native, blobs, clean, colour_space="sRGB").run(classes)
    plain(report)
    assert report["outcomes"] == [g.OUT_OF_DOMAIN]
    assert report["observation_only"] is True
    assert report["source_color_space_in_domain"] is False
    assert report["controls"]["documentMap/normal"] == {"compared": False}
    assert report["controls"]["meshMap/normal_base"]["covered_differing"] == [0, 0, 0, 0]
    assert report["stability"]["exr-infinite"]["covered"]["r1_r2_first"] == 1
    assert "h0_infinite" not in report


def test_painter_height_non_finite_words_are_reported_not_refused(
    setup: Setup, clean: Arrays
) -> None:
    job, authored, native, blobs, classes = setup
    texels = [tuple(int(v) for v in t) for t in np.argwhere(classes.covered)[:4]]
    for (y, x), word in zip(texels, (NAN, 0x7F800000, 0xFF800000, 0x80000000), strict=True):
        change(clean, job, g.HEIGHT_MAP, (y, x, 0), word=word)
    change(clean, job, g.HEIGHT_MAP, (*texels[0], 0), rid="r2", word=NAN | 1)
    report = build(job, authored, native, blobs, clean).run(classes)
    assert report["outcomes"] == [g.CONSISTENT]
    counts = report["height"]["covered"][0]
    assert counts == {
        "nan": 1,
        "positive_infinity": 1,
        "negative_infinity": 1,
        "positive_zero": mask.COUNTS["covered"] - 4,
        "negative_zero": 1,
        "other_finite": 0,
    }
    stability = report["height"]["word_stability"]["covered"]
    assert stability == {"repeat_r1": 0, "repeat_r2": 0, "r1_r2_first": 1, "r1_r2_second": 1}


def test_height_words_keep_a_non_finite_plane(tmp_path: Path, blobs: Blobs) -> None:
    words = np.zeros((SIZE, SIZE, 1), np.uint32)
    words[0, 0, 0] = NAN
    digest_, _ = blobs.add_exr(words, g.GREY)
    assert g.raw_words(blobs.paths[digest_], g.GREY)["Y"][0, 0] == NAN
    with pytest.raises(ValueError, match="non-finite"):
        p.exr_words(blobs.paths[digest_], g.GREY)


# -- Void before any record read -------------------------------------------------------------


def drop_a_map(manifest: dict[str, Any]) -> None:
    refs = manifest["private_records"]
    refs.remove(next(r for r in refs if r["kind"] == "exported_map"))


def duplicate_a_map(manifest: dict[str, Any]) -> None:
    refs = manifest["private_records"]
    maps = [r for r in refs if r["kind"] == "exported_map"]
    refs[refs.index(maps[1])] = dict(maps[0])


def another_description(manifest: dict[str, Any]) -> None:
    manifest["description"] += " changed"


def extra_ref_field(manifest: dict[str, Any]) -> None:
    manifest["private_records"][0]["note"] = "x"


@pytest.mark.parametrize(
    ("spoil", "message"),
    [
        (drop_a_map, "exactly 30 references|public manifest schema"),
        (duplicate_a_map, "duplicate references"),
        (another_description, "authored request"),
        (extra_ref_field, "reference fields|public manifest schema"),
    ],
)
def test_manifest_voids_before_any_record_read(
    setup: Setup, clean: Arrays, spoil: Callable[[dict[str, Any]], None], message: str
) -> None:
    job, authored, native, blobs, classes = setup
    built = build(job, authored, native, blobs, clean)
    spoil(built.manifest)
    with pytest.raises(ValueError, match=message):
        built.run(classes)
    assert built.reads == []


def test_store_joins_resolve_before_the_record_is_loaded(setup: Setup, clean: Arrays) -> None:
    job, authored, native, blobs, _ = setup
    built = build(job, authored, native, blobs, clean)
    loads: list[Any] = []

    class Unadmitted:
        def entry(self, *args: Any) -> None:
            return None

        def load(self, *args: Any) -> bytes:
            loads.append(args)
            raise AssertionError("loaded before the joins")

    read_record, _ = g.store_readers(Unadmitted())  # type: ignore[arg-type]
    with pytest.raises(ValueError, match="not admitted"):
        read_record(built.manifest, authored)
    assert loads == []


# -- Void record structure ------------------------------------------------------------------


def wrong_import_sha1(record: dict[str, Any]) -> None:
    for item in record["recordings"][0]["outputs"]:
        if item["output_id"] == "s3/import_project_resource":
            item["value"]["resource"]["version"] = "0" * 40


def template_height_format(record: dict[str, Any]) -> None:
    for recording_ in record["recordings"]:
        recording_["outputs"][0]["values"] = template_values({"Height": "L32F"})


def template_channel_missing(record: dict[str, Any]) -> None:
    sets = record["recordings"][1]["outputs"][0]["values"]["texture_sets"]
    del sets[request.TEXTURE_SET]["stacks"][""]["SpecularRoughness"]


def missing_map(record: dict[str, Any]) -> None:
    outputs = record["recordings"][1]["outputs"]
    outputs.remove(next(o for o in outputs if o["kind"] == "exported_map"))


def other_session(record: dict[str, Any]) -> None:
    record["recordings"][1]["session_id"] = "another"


def stale_handle(record: dict[str, Any]) -> None:
    for item in record["recordings"][1]["outputs"]:
        if item["output_id"] == "identity/s6":
            item["value"]["uid_same_as_recorded"] = False


def cleanup_left_a_root(record: dict[str, Any]) -> None:
    record["recordings"][0]["outputs"][1]["value"]["after_root_count"] = 1


def wrong_export_settings(record: dict[str, Any]) -> None:
    for item in record["recordings"][0]["outputs"]:
        if item["kind"] == "exported_map":
            item["export_settings"]["dithering"] = True
            return


def wrong_bit_depth(record: dict[str, Any]) -> None:
    for item in record["recordings"][0]["outputs"]:
        if item["kind"] == "exported_map":
            item["storage_format"]["bits_per_channel"] = 8
            return


@pytest.mark.parametrize(
    ("spoil", "message"),
    [
        (wrong_import_sha1, "SHA-1 of the pinned input"),
        (template_height_format, "template format of Height"),
        (template_channel_missing, "template channel set"),
        (missing_map, "closed output inventory of r2"),
        (other_session, "same process lifecycle"),
        (stale_handle, "fresh node handle of r2"),
        (cleanup_left_a_root, "cleanup receipt"),
        (wrong_export_settings, "export settings of step 35"),
        (wrong_bit_depth, "container or bit depth of step 35"),
    ],
)
def test_record_structure_voids(
    setup: Setup, clean: Arrays, spoil: Callable[[dict[str, Any]], None], message: str
) -> None:
    job, authored, native, blobs, classes = setup
    built = build(job, authored, native, blobs, clean)
    built.respoil(spoil)
    with pytest.raises(ValueError, match=message):
        built.run(classes)


def test_a_blob_whose_bytes_differ_is_void(setup: Setup, clean: Arrays) -> None:
    job, authored, native, blobs, classes = setup
    built = build(job, authored, native, blobs, clean)
    ref = next(r for r in built.manifest["private_records"] if r["kind"] == "exported_map")
    other = next(path for digest_, path in built.paths.items() if digest_ != ref["sha256"])
    built.paths = {**built.paths, ref["sha256"]: other}
    with pytest.raises(ValueError, match="blob hash or size"):
        built.run(classes)


def test_a_reference_size_that_is_not_the_records_is_void(setup: Setup, clean: Arrays) -> None:
    job, authored, native, blobs, classes = setup
    built = build(job, authored, native, blobs, clean)
    ref = next(r for r in built.manifest["private_records"] if r["kind"] == "exported_map")
    ref["size_bytes"] += 1
    with pytest.raises(ValueError, match=r"references differ|map references"):
        built.run(classes)


# -- Void pixels, prediction and mask --------------------------------------------------------


def test_a_non_finite_painter_normal_is_void(setup: Setup, clean: Arrays) -> None:
    job, authored, native, blobs, classes = setup
    y, x = first(classes.uncovered)
    change(clean, job, g.NORMAL_MAP, (y, x, 1), fmt="exr", pad="infinite", word=NAN)
    with pytest.raises(ValueError, match="non-finite"):
        build(job, authored, native, blobs, clean).run(classes)


@pytest.mark.parametrize(
    ("name", "message"),
    [
        (g.DOCUMENT_NORMAL, "documentMap/normal control does not qualify"),
        (g.MESH_NORMAL, "meshMap/normal_base control does not qualify"),
    ],
)
def test_a_control_that_does_not_qualify_is_void(
    setup: Setup, clean: Arrays, name: str, message: str
) -> None:
    job, authored, native, blobs, classes = setup
    change(clean, job, name, first(classes.covered))
    with pytest.raises(ValueError, match=message):
        build(job, authored, native, blobs, clean).run(classes)


@pytest.mark.parametrize(
    ("where", "pad", "message"),
    [
        ("covered", "passthrough", "covered png-passthrough texels are not stable"),
        ("uncovered", "infinite", "uncovered png-infinite texels unstable"),
    ],
)
def test_unstable_texels_are_void(
    setup: Setup, clean: Arrays, where: str, pad: str, message: str
) -> None:
    job, authored, native, blobs, classes = setup
    change(clean, job, g.NORMAL_MAP, first(classes.get(where)), fmt="png", pad=pad, rid="r2")
    with pytest.raises(ValueError, match=message):
        build(job, authored, native, blobs, clean).run(classes)


def incomplete(prediction_: g.NativePrediction) -> None:
    prediction_["receipt"]["complete"] = False


def conformant(prediction_: g.NativePrediction) -> None:
    prediction_["receipt"]["conformant"] = True


def mask_pin(prediction_: g.NativePrediction) -> None:
    prediction_["receipt"]["mask"]["edge"]["count"] += 1


def decoded_digest(prediction_: g.NativePrediction) -> None:
    prediction_["words"]["uzp_sphere_n.png"][0, 0, 0] ^= 1


def half_words(prediction_: g.NativePrediction) -> None:
    words = prediction_["words"]["uzp_sphere_h.exr"]
    words["Y"] = words["Y"].astype(np.uint16)


@pytest.mark.parametrize(
    ("spoil", "message"),
    [
        (incomplete, "native receipt flags"),
        (conformant, "native receipt flags"),
        (mask_pin, "native receipt mask pins"),
        (decoded_digest, "decoded digest differs"),
        (half_words, "native Y words"),
    ],
)
def test_prediction_pins_void(
    setup: Setup, clean: Arrays, spoil: Callable[[g.NativePrediction], None], message: str
) -> None:
    job, authored, native, blobs, classes = setup
    built = build(job, authored, native, blobs, clean)
    spoil(built.prediction)
    with pytest.raises(ValueError, match=message):
        built.run(classes)


def test_a_mask_that_is_not_the_frozen_one_is_void(setup: Setup, clean: Arrays) -> None:
    job, authored, native, blobs, classes = setup
    edge = classes.edge.copy()
    edge[first(classes.interior)] = True
    spoiled = mask.Classes(classes.covered, classes.interior, edge, classes.uncovered)
    with pytest.raises(ValueError, match="edge texels are not the frozen ones"):
        build(job, authored, native, blobs, clean).run(spoiled)
