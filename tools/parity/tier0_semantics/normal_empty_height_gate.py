"""Decision 245 section 2's offline qualification gate for the admitted recording
`export-padding-normal-empty-height` (parity/reports/phase1/normal-empty-height-freeze.md).

`qualify` is the real entry: it checks the native receipt file against a coordinator-frozen
SHA-256, verifies it with `normal_empty_height_native.verify_receipt` and wires the private
store. `gate_seam` is the test seam, with every input supplied; it is pure apart from those
callables and the public repository files it rehashes (the authored request and the pinned
inputs). Both refuse (raise `ValueError`) every void condition and otherwise return a report of
counts and outcome names only, never pixel values, marked nonconformant. Nothing is admitted, no
guard is lifted and no tolerance applies: every comparison is of uint16 codes or float32 words.

Order, as the freeze note declares it:

1. Before any record read: the manifest is exactly the authored request apart from its
   `private_records`, which are exactly 30 unique references (the golden record, the
   environment record and 28 exported maps, 14 per recording). The store joins are resolved by
   `read_record` before it reads (`store_readers` wires `filter_context_validation`'s Legacy
   `_receipt_data`, whose `require_admitted_refs` precedes every load, and
   `_validate_receipt_record`).
2. Record structure: r1 `same_session` and r2 `after_save_reopen` of one process, each with a
   closed output inventory; two import receipts whose `version` is the SHA-1 of the pinned
   input's bytes (decision 194), `name` and `context` kept as measured; the cleanup receipt
   (`normal_empty_height.validate_cleanup`), the fresh node handle and the reopen rebind;
   `normal_empty_height.validate_pair`; the observed template is exactly the five frozen
   channels with their formats. A fill source colour space other than `NormalXYZLeft` gives
   `prediction_out_of_domain`: no prediction comparison is made, and the Painter-only counts are
   reported as observations only. No alias is mapped.
3. Map identities: keyed by step, export settings, channels, bit depth and container exact,
   256 x 256, each blob's SHA-256 and size checked; decoded through
   `normal_empty_height_prediction.exr_words` and `png16_rgb`: a non-finite word of an
   `infinite` Normal or a Normal control voids. Painter's Height control and its `passthrough`
   Normal are decoded by this module's `raw_words`, which keeps non-finite words: the Height's
   counts and word stability are an observation, never a premise about the Height the virtual
   normal reads, and uncovered `passthrough` texels are counted, non-finite ones included, while
   a non-finite covered `passthrough` texel voids.
4. Before any pixel comparison: the native prediction as `verify_receipt` returns it
   (`NativePrediction`), re-checked here: the receipt nonconformant and complete, its mask pins
   the frozen ones, and the decoded digests of its words; and the fixed texel classes
   (`normal_empty_height_mask.frozen_classes`).
5. The controls qualify first (covered `documentMap/normal` equal to the native prediction,
   covered `meshMap/normal_base` equal to decision 079 F1's float32(code / 65535) of normal-b),
   then the covered repeats and r1 = r2 in both formats and paddings, the uncovered `infinite`
   stability (decision 293), covered `passthrough` against covered `infinite` (and against the
   prediction only where those two are equal), uncovered `passthrough` as descriptive counts,
   and last H0 under `infinite` only, interior and edge counted apart.
"""

from __future__ import annotations

import hashlib
import json
import re
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path
from typing import Any, TypedDict, cast

import numpy as np
import numpy.typing as npt

from tools.parity.filter_context_validation import _receipt_data, _validate_receipt_record
from tools.parity.ocio16_raw_readout_admission import output, step_output
from tools.parity.preserve_diagnostic_evidence import file_fingerprint
from tools.parity.recorder import vocabulary as ps
from tools.parity.recorder.capture import MEDIA_TYPES, exr_format, png_format
from tools.parity.recorder.environment import ENVIRONMENT_KIND, ENVIRONMENT_RECORD_ID
from tools.parity.recorder.job import ExportStep, OutputMap, canonical_json
from tools.parity.recorder.output import GOLDEN_RECORD_ID, private_record_refs, slug
from tools.parity.recorder.probes import GET_NODE_BY_UID, probe_job_from_manifest
from tools.parity.recorder.resource_qualification import exr_fields
from tools.parity.recorder.session import RecorderError
from tools.parity.recorder.texture import output_safe
from tools.parity.schemas import Schema, validation_errors
from tools.parity.store.store import OracleStore, load_oracle, locate
from tools.parity.tier0_semantics import normal_empty_height as request
from tools.parity.tier0_semantics import normal_empty_height_mask as fixed_mask
from tools.parity.tier0_semantics import normal_empty_height_prediction as native

SCHEMA = "uzpainter/normal-empty-height-gate/1"
SIZE = native.SIZE
RECORDINGS = (("r1", "same_session"), ("r2", "after_save_reopen"))
MAPS_PER_RECORDING = 14
REF_COUNT = 2 + 2 * MAPS_PER_RECORDING
NORMAL_MAP = "Normal_OpenGL"
HEIGHT_MAP = "height"
DOCUMENT_NORMAL = "normal"
MESH_NORMAL = "normal_base"
RGB = ("R", "G", "B")
GREY = ("Y",)  # Painter's and the native writer's grey OpenEXR channel (decision 089)
OUTPUT_FIELDS = frozenset(
    {"output_id", "kind", "texture_set", "map", "blob", "storage_format", "export_settings"}
)
REF_FIELDS = frozenset({"record_id", "kind", "sha256", "size_bytes"})
# fileFormat -> (sample type, bits per channel) of the frozen containers.
SAMPLES = {"png": ("uint", 16), "exr": ("float", 32)}

# Outcome names: the freeze note's four rows plus the colour domain's refusal to compare.
CONSISTENT = "consistent_with_h0"
EDGE_REFUTED = "complete_prediction_refuted_on_edge"
INTERIOR_VOID = "interior_void_diagnose"
PASSTHROUGH_DIFFERS = "passthrough_differs_reported"
OUT_OF_DOMAIN = "prediction_out_of_domain"
OUTCOMES = (CONSISTENT, EDGE_REFUTED, INTERIOR_VOID, PASSTHROUGH_DIFFERS, OUT_OF_DOMAIN)

# relativePath -> fileName of the native prediction's written files (the two positive runs).
NATIVE_FILES = {**native.planned("exr32-infinite"), **native.planned("png16-infinite")}
HEX64 = re.compile(r"[0-9a-f]{64}")

Plane = npt.NDArray[Any]
Mask = npt.NDArray[np.bool_]
ReadRecord = Callable[[dict[str, Any], dict[str, Any]], tuple[dict[str, Any], bytes]]
ReadBlob = Callable[[dict[str, Any]], Path]


def require(ok: bool, message: str) -> None:
    if not ok:
        raise ValueError(message)


def equal(actual: Any, expected: Any, message: str) -> None:
    require(canonical_json(actual) == canonical_json(expected), message)


def hex64(value: Any) -> bool:
    return type(value) is str and HEX64.fullmatch(value) is not None


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


class NativePrediction(TypedDict):
    """What `normal_empty_height_native.verify_receipt` returns: the verified receipt and the
    decoded native files. `words` maps each written file's relativePath to its float32 words
    by channel ({"R", "G", "B"} or {"Y"}, uint32 (256, 256)), or, for the PNG 16 Normal, to its
    uint16 (256, 256, 3) codes."""

    receipt: dict[str, Any]
    words: dict[str, Any]


def array_sha256(values: Plane) -> str:
    """SHA-256 of an array's C-order little-endian bytes."""
    little = np.ascontiguousarray(values, dtype=values.dtype.newbyteorder("<"))
    return sha256(little.tobytes(order="C"))


def stacked(words: dict[str, npt.NDArray[np.uint32]], channels: tuple[str, ...]) -> Plane:
    return np.stack([words[c] for c in channels], axis=-1)


def raw_words(path: Path, channels: tuple[str, ...]) -> dict[str, npt.NDArray[np.uint32]]:
    """The float32 words of each channel of a single-part 256 x 256 FLOAT OpenEXR file, read from
    its own path, unchanged by the read. Unlike `exr_words`, whose finite-only rule belongs to
    the native prediction and to the decisive Painter files, a NaN or an infinity is kept as its
    word: Painter's Height control and uncovered `passthrough` texels are observations."""
    import OpenEXR

    data = path.read_bytes()
    require(data[:4] == native.EXR_SIGNATURE, f"{path.name}: EXR signature")
    header = exr_fields(data)
    require(
        (header["width"], header["height"]) == (SIZE, SIZE)
        and sorted(header["channel_names"]) == sorted(channels)
        and header["sample_types"] == ["float"] * len(channels),
        f"{path.name}: EXR header",
    )
    before = file_fingerprint(path)
    require(before == (sha256(data), len(data)), f"{path.name}: fingerprint")
    words: dict[str, npt.NDArray[np.uint32]] = {}
    with OpenEXR.File(str(path), separate_channels=True) as image:
        require(len(image.parts) == 1, f"{path.name}: one EXR part")
        found = image.channels()
        require(set(found) == set(channels), f"{path.name}: EXR channels")
        for name in channels:
            channel = found[name]
            require(channel.xSampling == channel.ySampling == 1, f"{path.name}: {name} sampling")
            plane = np.asarray(channel.pixels)
            require(
                plane.dtype == np.dtype(np.float32) and plane.shape == (SIZE, SIZE),
                f"{path.name}: {name} FLOAT32 plane",
            )
            words[name] = plane.view(np.uint32).copy()
    require(file_fingerprint(path) == before, f"{path.name}: changed while read")
    return words


def non_finite(words: Plane) -> Mask:
    """Texels where any channel's word is a NaN or an infinity."""
    result: Mask = np.any(~np.isfinite(words.view(np.float32)), axis=-1)
    return result


def validate_manifest(manifest: dict[str, Any], authored: dict[str, Any]) -> list[dict[str, Any]]:
    """The manifest is the authored request but for its 30 unique private references."""
    require(not validation_errors(manifest, Schema.GOLDEN_PUBLIC), "public manifest schema")
    equal(
        {k: v for k, v in manifest.items() if k != "private_records"},
        {k: v for k, v in authored.items() if k != "private_records"},
        "manifest differs from the authored request",
    )
    refs = manifest["private_records"]
    require(type(refs) is list and len(refs) == REF_COUNT, f"exactly {REF_COUNT} references")
    for ref in refs:
        require(
            type(ref) is dict
            and set(ref) == REF_FIELDS
            and type(ref["record_id"]) is str
            and type(ref["kind"]) is str
            and hex64(ref["sha256"])
            and type(ref["size_bytes"]) is int
            and ref["size_bytes"] > 0,
            "reference fields",
        )
    ids = [ref["record_id"] for ref in refs]
    require(len(set(ids)) == len(ids), "duplicate references")
    fixed = sorted((r["kind"], r["record_id"]) for r in refs if r["kind"] != "exported_map")
    require(
        fixed
        == sorted(
            [("private_oracle_record", GOLDEN_RECORD_ID), (ENVIRONMENT_KIND, ENVIRONMENT_RECORD_ID)]
        )
        and sum(r["kind"] == "exported_map" for r in refs) == 2 * MAPS_PER_RECORDING,
        "reference kinds",
    )
    result: list[dict[str, Any]] = refs
    return result


@dataclass(frozen=True)
class Capture:
    """One authored export done twice in a row: its two steps and maps."""

    file_format: str
    padding: str
    steps: tuple[ExportStep, ExportStep]


def captures(exports: tuple[ExportStep, ...]) -> list[Capture]:
    require(len(exports) == 2 * len(request.CAPTURES), "authored export count")
    found = []
    for index, (maps, file_format, bit_depth, padding) in enumerate(request.CAPTURES):
        first, second = exports[2 * index], exports[2 * index + 1]
        for export in (first, second):
            equal(
                [[f"{m.map_type}/{m.name}:{m.channels}" for m in export.maps], export.parameters],
                [
                    maps,
                    {
                        "fileFormat": file_format,
                        "bitDepth": str(bit_depth),
                        "dithering": False,
                        "paddingAlgorithm": padding,
                    },
                ],
                "authored capture",
            )
        require(second.step == first.step + 1, "a capture's repeat follows it")
        found.append(Capture(file_format, padding, (first, second)))
    return found


def map_output_id(stack: str, export: ExportStep, out: OutputMap) -> str:
    parts = [output_safe(request.TEXTURE_SET), *([output_safe(stack)] if stack else [])]
    return "/".join([*parts, out.stem, f"step{export.step}"])


def template_stack(recording: dict[str, Any]) -> str:
    """The single stack's name; the observed channels are exactly the frozen five and formats."""
    template = output(recording, "template/texture-sets")
    require(template.get("kind") == "template_capture", "template kind")
    sets = template["values"]["texture_sets"]
    require(type(sets) is dict and set(sets) == {request.TEXTURE_SET}, "texture set identity")
    stacks = sets[request.TEXTURE_SET]["stacks"]
    require(type(stacks) is dict and len(stacks) == 1, "stack count")
    stack, channels = next(iter(stacks.items()))
    require(type(stack) is str and type(channels) is dict, "stack channels")
    frozen = {name: fmt for name, fmt, _ in native.TEMPLATE_CHANNELS}
    require(set(channels) == set(frozen), "template channel set differs from the frozen one")
    for name, fmt in frozen.items():
        descriptor = request.channel_descriptor(channels[name], name)
        require(descriptor["format"] == fmt, f"template format of {name} differs")
    result: str = stack
    return result


def import_identities(r1: dict[str, Any], imports: list[Any]) -> dict[str, dict[str, str]]:
    """Measured import identities; `version` must be the SHA-1 of the pinned input's bytes."""
    identities: dict[str, dict[str, str]] = {}
    for step in imports:
        name = step.args["input"]
        value = step_output(r1, step)["value"]
        require(type(value) is dict and set(value) == {"resource"}, f"import receipt of {name}")
        identity = value["resource"]
        require(
            type(identity) is dict
            and set(identity) == {"context", "name", "version"}
            and all(request.nonempty(v) for v in identity.values()),
            f"import identity of {name}",
        )
        data = native.input_path(name).read_bytes()  # refused unless its SHA-256 is the pin
        require(
            identity["version"] == hashlib.sha1(data).hexdigest(),
            f"import version of {name} is not the SHA-1 of the pinned input",
        )
        identities[name] = dict(identity)
    return identities


def validate_structure(
    record: dict[str, Any], authored: dict[str, Any]
) -> tuple[dict[str, Any], list[Capture], dict[str, str]]:
    """Lifecycle, closed inventories, receipts, handles and `validate_pair`; returns the
    measured state, the captures and each recording's stack name."""
    require(
        record.get("golden_id") == authored["golden_id"] and record.get("tier") == "0",
        "record identity",
    )
    rounds = record["recordings"]
    require(type(rounds) is list and len(rounds) == 2, "recording count")
    equal(
        [[r["recording_id"], r["condition"]] for r in rounds],
        [list(pair) for pair in RECORDINGS],
        "recording identities",
    )
    require(
        request.nonempty(rounds[0]["session_id"])
        and rounds[0]["session_id"] == rounds[1]["session_id"],
        "same process lifecycle",
    )
    job = probe_job_from_manifest(authored)
    found = captures(job.exports)
    inserts = [s for s in job.state_steps if s.call == ps.INSERT_FILL]
    imports = [s for s in job.state_steps if s.call == ps.IMPORT_RESOURCE]
    cleanups = [s for s in job.state_steps if s.args.get("initial_root") is True]
    require(len(inserts) == 1 and len(imports) == 2, "setup identity")
    require(len(cleanups) == 1 and cleanups[0].step == 2, "owned cleanup step")
    node = inserts[0].step
    stacks: dict[str, str] = {}
    for index, recording in enumerate(rounds):
        rid = recording["recording_id"]
        stack = template_stack(recording)
        stacks[rid] = stack
        required = {"template/texture-sets", f"identity/s{node}"}
        required.update(s.output_id for s in job.probe_steps)
        required.update(
            map_output_id(stack, export, out) for export in job.exports for out in export.maps
        )
        required.update(
            {s.output_id for s in job.state_steps} if index == 0 else {"identity/reopen"}
        )
        identities = [o.get("output_id") for o in recording["outputs"]]
        require(
            len(identities) == len(set(identities)) and set(identities) == required,
            f"closed output inventory of {rid}",
        )
        equal(
            output(recording, f"identity/s{node}"),
            {
                "output_id": f"identity/s{node}",
                "kind": "api_readback",
                "call": GET_NODE_BY_UID,
                "args": {"node_step": node},
                "value": {
                    "present": True,
                    "uid_same_as_recorded": True,
                    "uid_resolves_to_node": True,
                },
            },
            f"fresh node handle of {rid}",
        )
    rebind = output(rounds[1], "identity/reopen")
    equal(
        {k: v for k, v in rebind.items() if k != "value"},
        {
            "output_id": "identity/reopen",
            "kind": "api_readback",
            "call": GET_NODE_BY_UID,
            "args": {},
        },
        "reopen context",
    )
    value: Any = rebind.get("value")
    require(type(value) is dict and set(value) == {"found_by"}, "reopen value")
    found_by = value["found_by"]
    require(
        type(found_by) is dict
        and set(found_by) == {str(node)}
        and found_by[str(node)] in {"uid", "location"},
        "reopen identity",
    )
    for step in job.state_steps:
        step_output(rounds[0], step)
    cleanup = step_output(rounds[0], cleanups[0])["value"]
    created = cleanup.get("created_project_uuid") if type(cleanup) is dict else None
    created_uuid = created if type(created) is str else ""
    request.validate_cleanup(cleanup, created_uuid)
    imported = import_identities(rounds[0], imports)
    measured = request.validate_pair(rounds, authored, imported, created_uuid, cleanup)
    return measured, found, stacks


def validate_map_output(
    item: dict[str, Any], stack: str, export: ExportStep, out: OutputMap
) -> None:
    file_format = export.parameters["fileFormat"]
    require(set(item) == OUTPUT_FIELDS and item["kind"] == "exported_map", "map output fields")
    equal(
        [item["texture_set"], item["map"]],
        [request.TEXTURE_SET + (f"/{stack}" if stack else ""), out.name],
        "map identity",
    )
    settings = item["export_settings"]
    require(type(settings) is dict and request.nonempty(settings.get("encoding_basis")), "basis")
    equal(
        {k: v for k, v in settings.items() if k != "encoding_basis"},
        {
            **export.parameters,
            "step": export.step,
            "map_type": out.map_type,
            "map_channels": out.channels,
        },
        f"export settings of step {export.step}",
    )
    blob = item["blob"]
    require(
        type(blob) is dict
        and set(blob) == {"sha256", "size_bytes", "media_type"}
        and blob["media_type"] == MEDIA_TYPES[file_format],
        "map blob container",
    )
    storage = item["storage_format"]
    sample_type, bits = SAMPLES[file_format]
    require(
        type(storage) is dict
        and set(storage) == {"container", "sample_type", "bits_per_channel", "channels", "encoding"}
        and request.nonempty(storage["encoding"]),
        "map storage fields",
    )
    equal(
        [storage["container"], storage["sample_type"], storage["bits_per_channel"]],
        [file_format, sample_type, bits],
        f"container or bit depth of step {export.step}",
    )
    equal(storage["channels"], len(out.channels), f"map channels of step {export.step}")


@dataclass(frozen=True)
class Blob:
    path: Path
    sha256: str
    size_bytes: int


def verified_blobs(
    record: dict[str, Any],
    record_bytes: bytes,
    refs: list[dict[str, Any]],
    found: list[Capture],
    stacks: dict[str, str],
    read_blob: ReadBlob,
) -> dict[tuple[str, int, str], Blob]:
    """(recording, step, map name) -> its verified blob; the references are exactly the
    recorder's own (`private_record_refs`) plus the environment record."""
    golden = next(r for r in refs if r["record_id"] == GOLDEN_RECORD_ID)
    equal(
        [sha256(record_bytes), len(record_bytes)],
        [golden["sha256"], golden["size_bytes"]],
        "record hash or size differs",
    )
    equal(json.loads(record_bytes), record, "record differs from its bytes")
    sizes = {r["sha256"]: r["size_bytes"] for r in refs if r["kind"] == "exported_map"}
    environment = next(r for r in refs if r["record_id"] == ENVIRONMENT_RECORD_ID)
    try:
        expected = [*private_record_refs(record_bytes, record, sizes), environment]
    except RecorderError as error:
        raise ValueError(f"map references: {error}") from error
    equal(
        sorted(refs, key=lambda r: str(r["record_id"])),
        sorted(expected, key=lambda r: str(r["record_id"])),
        "references differ from the record's maps",
    )
    by_id = {r["record_id"]: r for r in refs}
    blobs: dict[tuple[str, int, str], Blob] = {}
    for recording in record["recordings"]:
        rid = recording["recording_id"]
        for capture in found:
            for export in capture.steps:
                for out in export.maps:
                    identity = map_output_id(stacks[rid], export, out)
                    item = output(recording, identity)
                    validate_map_output(item, stacks[rid], export, out)
                    ref = by_id[f"{slug(rid)}-{slug(identity)}"]
                    equal(
                        [item["blob"]["sha256"], item["blob"]["size_bytes"]],
                        [ref["sha256"], ref["size_bytes"]],
                        f"map reference of {identity}",
                    )
                    path = read_blob(ref)
                    data = path.read_bytes()
                    equal(
                        [sha256(data), len(data)],
                        [ref["sha256"], ref["size_bytes"]],
                        f"blob hash or size of {rid} {identity}",
                    )
                    measured = (
                        png_format(data) if capture.file_format == "png" else exr_format(data)
                    )
                    storage = item["storage_format"]
                    equal(
                        [measured.container, measured.sample_type, measured.bits_per_channel],
                        [storage["container"], storage["sample_type"], storage["bits_per_channel"]],
                        f"measured container of {rid} {identity}",
                    )
                    equal(measured.channels, storage["channels"], f"measured channels {identity}")
                    blobs[(rid, export.step, out.name)] = Blob(path, ref["sha256"], len(data))
    return blobs


def native_planes(relative: str, words: Any) -> tuple[Plane, dict[str, Plane]]:
    """One native file's (256, 256, channels) values and its arrays by digest key, refused
    unless their keys, dtypes and shapes are exactly the agreed ones."""
    if relative.endswith(".png"):
        require(
            isinstance(words, np.ndarray)
            and words.dtype == np.dtype(np.uint16)
            and words.shape == (SIZE, SIZE, 3),
            f"{relative}: native codes",
        )
        return words, {"codes": words}
    channels = GREY if NATIVE_FILES[relative] == "h" else RGB
    require(type(words) is dict and set(words) == set(channels), f"{relative}: native channels")
    for name in channels:
        plane = words[name]
        require(
            isinstance(plane, np.ndarray)
            and plane.dtype == np.dtype(np.uint32)
            and plane.shape == (SIZE, SIZE),
            f"{relative}: native {name} words",
        )
    return stacked(words, channels), {name: words[name] for name in channels}


def validate_prediction(prediction: NativePrediction) -> dict[str, Plane]:
    """Re-checks what the gate relies on in a verified native prediction: the receipt is
    nonconformant and complete, its mask pins are the frozen classes, and the decoded digests
    of `words` are the receipt's. Returns the native values by file name (`n.exr`, `n.png`,
    `h.exr`, `normal.exr`, `normal_base.exr`)."""
    require(
        type(prediction) is dict and set(prediction) == {"receipt", "words"},
        "prediction fields",
    )
    receipt, words = prediction["receipt"], prediction["words"]
    require(type(receipt) is dict, "native receipt")
    require(
        receipt.get("conformant") is False and receipt.get("complete") is True,
        "native receipt flags",
    )
    equal(
        receipt.get("mask"),
        {
            name: {"count": count, "sha256": fixed_mask.DIGESTS[name]}
            for name, count in fixed_mask.COUNTS.items()
        },
        "native receipt mask pins",
    )
    outputs = receipt.get("outputs")
    require(
        type(outputs) is dict and set(outputs) == set(NATIVE_FILES),
        "native receipt outputs",
    )
    assert outputs is not None
    require(type(words) is dict and set(words) == set(NATIVE_FILES), "native words")
    decoded: dict[str, Plane] = {}
    for relative in sorted(NATIVE_FILES):
        values, arrays = native_planes(relative, words[relative])
        entry = outputs[relative]
        require(type(entry) is dict and "decoded" in entry, f"{relative}: native output pin")
        equal(
            entry["decoded"],
            {key: array_sha256(array) for key, array in arrays.items()},
            f"{relative}: decoded digest differs",
        )
        decoded[NATIVE_FILES[relative] + relative[relative.rindex(".") :]] = values
    return decoded


def validate_mask(classes: fixed_mask.Classes) -> None:
    for name, count in fixed_mask.COUNTS.items():
        found = classes.get(name)
        require(
            found.dtype == np.bool_
            and found.shape == (SIZE, SIZE)
            and int(found.sum()) == count
            and fixed_mask.digest(found) == fixed_mask.DIGESTS[name],
            f"the {name} texels are not the frozen ones",
        )
    require(
        np.array_equal(classes.covered, classes.interior | classes.edge)
        and not bool(np.any(classes.interior & classes.edge))
        and np.array_equal(classes.uncovered, ~classes.covered),
        "texel classes do not partition the tile",
    )


def decode_blob(blob: Blob, channels: tuple[str, ...] | None, *, finite: bool) -> Plane:
    """`channels` None: a PNG 16 RGB; otherwise an OpenEXR file's words, through `exr_words`
    when `finite` (non-finite refused) or `raw_words` (non-finite kept)."""
    if channels is None:
        values: Plane = native.png16_rgb(blob.path)
    elif finite:
        values = stacked(native.exr_words(blob.path, channels), channels)
    else:
        values = stacked(raw_words(blob.path, channels), channels)
    require(
        file_fingerprint(blob.path) == (blob.sha256, blob.size_bytes),
        f"{blob.path.name}: blob changed while decoded",
    )
    return values


def differing(left: Plane, right: Plane, where: Mask) -> int:
    """Texels of `where` where any channel's code or word differs."""
    return int(np.count_nonzero(np.any(left != right, axis=-1) & where))


Copies = dict[tuple[str, int], Plane]  # (recording, repeat index) -> values


def stability(copies: Copies, where: Mask) -> dict[str, int]:
    """Texels of `where` differing between the repeats of each recording and between r1 and r2."""
    return {
        "repeat_r1": differing(copies[("r1", 0)], copies[("r1", 1)], where),
        "repeat_r2": differing(copies[("r2", 0)], copies[("r2", 1)], where),
        "r1_r2_first": differing(copies[("r1", 0)], copies[("r2", 0)], where),
        "r1_r2_second": differing(copies[("r1", 1)], copies[("r2", 1)], where),
    }


def against(copies: Copies, expected: Plane, where: Mask) -> list[int]:
    return [differing(copies[key], expected, where) for key in sorted(copies)]


def height_counts(words: Plane, where: Mask) -> dict[str, int]:
    plane = words[..., 0]
    floats = plane.view(np.float32)
    selected = {
        "nan": np.isnan(floats),
        "positive_infinity": floats == np.float32(np.inf),
        "negative_infinity": floats == np.float32(-np.inf),
        "positive_zero": plane == 0,
        "negative_zero": plane == 0x80000000,
    }
    selected["other_finite"] = np.isfinite(floats) & ~selected["positive_zero"]
    selected["other_finite"] &= ~selected["negative_zero"]
    return {name: int(np.count_nonzero(m & where)) for name, m in selected.items()}


def copies_of(
    blobs: dict[tuple[str, int, str], Blob],
    capture: Capture,
    name: str,
    channels: tuple[str, ...] | None,
    *,
    finite: bool = True,
) -> Copies:
    return {
        (rid, k): decode_blob(blobs[(rid, export.step, name)], channels, finite=finite)
        for rid, _ in RECORDINGS
        for k, export in enumerate(capture.steps)
    }


def gate_seam(
    manifest: dict[str, Any],
    read_record: ReadRecord,
    read_blob: ReadBlob,
    prediction: NativePrediction,
    mask: fixed_mask.Classes,
) -> dict[str, Any]:
    """The gate with every input supplied: the test seam. The real entry is `qualify`, which
    verifies the frozen native receipt itself and wires the private store.

    Raises `ValueError` when void, else returns counts and outcomes only.
    `read_record(manifest, authored)` resolves the admitted joins before it reads and returns
    the verified record and its bytes; `read_blob(ref)` the path of a verified blob."""
    authored = request.request()
    refs = validate_manifest(manifest, authored)
    record, record_bytes = read_record(manifest, authored)
    measured, found, stacks = validate_structure(record, authored)
    in_domain = measured["source_color_space"] == native.SOURCE_COLOR_SPACE
    blobs = verified_blobs(record, record_bytes, refs, found, stacks, read_blob)
    predicted = validate_prediction(prediction)
    validate_mask(mask)
    covered, uncovered = mask.covered, mask.uncovered
    interior, edge = mask.interior, mask.edge

    normal = {(c.file_format, c.padding): c for c in found if c.steps[0].maps[0].name == NORMAL_MAP}
    (control,) = [c for c in found if c.steps[0].maps[0].name != NORMAL_MAP]
    painter: dict[tuple[str, str], Copies] = {}
    passthrough_non_finite: list[int] = []
    for (fmt, padding), capture in sorted(normal.items()):
        if fmt == "png":
            painter[(fmt, padding)] = copies_of(blobs, capture, NORMAL_MAP, None)
        elif padding == "infinite":
            painter[(fmt, padding)] = copies_of(blobs, capture, NORMAL_MAP, RGB)
        else:
            # Uncovered `passthrough` texels decide nothing: their words are kept, NaN and
            # infinities counted. The decisive covered texels stay finite.
            copies = copies_of(blobs, capture, NORMAL_MAP, RGB, finite=False)
            for key in sorted(copies):
                bad = non_finite(copies[key])
                require(
                    not bool(np.any(bad & covered)),
                    f"non-finite covered {fmt}-{padding} sample in {key[0]}",
                )
                passthrough_non_finite.append(int(np.count_nonzero(bad & uncovered)))
            painter[(fmt, padding)] = copies
    document = copies_of(blobs, control, DOCUMENT_NORMAL, RGB)
    mesh = copies_of(blobs, control, MESH_NORMAL, RGB)
    height = copies_of(blobs, control, HEIGHT_MAP, GREY, finite=False)
    codes = native.png16_rgb(native.input_path(request.MESH_MAP_INPUT))
    f1 = (codes.astype(np.float64) / 65535.0).astype(np.float32).view(np.uint32)

    report: dict[str, Any] = {
        "schema": SCHEMA,
        "golden_id": authored["golden_id"],
        "conformant": False,
        "admitted": False,
        "guards_lifted": False,
        "tolerance": None,
        "comparison": "exact uint16 codes and float32 words",
        "references": len(refs),
        "maps": len(blobs),
        "texel_counts": dict(fixed_mask.COUNTS),
        "source_color_space_in_domain": in_domain,
        "observation_only": not in_domain,
    }
    controls: dict[str, Any] = {
        "meshMap/normal_base": {"covered_differing": against(mesh, f1, covered)},
    }
    if in_domain:
        controls["documentMap/normal"] = {
            "covered_differing": against(document, predicted["normal.exr"], covered)
        }
    else:
        controls["documentMap/normal"] = {"compared": False}
    report["controls"] = controls
    report["control_stability"] = {
        "documentMap/normal": stability(document, covered),
        "meshMap/normal_base": stability(mesh, covered),
    }
    report["height"] = {
        "covered": [height_counts(height[key], covered) for key in sorted(height)],
        "uncovered": [height_counts(height[key], uncovered) for key in sorted(height)],
        "word_stability": {
            "covered": stability(height, covered),
            "uncovered": stability(height, uncovered),
        },
    }
    report["stability"] = {
        f"{fmt}-{padding}": {
            "covered": stability(copies, covered),
            "uncovered": stability(copies, uncovered),
        }
        for (fmt, padding), copies in sorted(painter.items())
    }
    report["uncovered_passthrough_non_finite"] = {"exr": passthrough_non_finite}
    padding_difference = {
        fmt: {
            name: differing(
                painter[(fmt, "passthrough")][("r1", 0)],
                painter[(fmt, "infinite")][("r1", 0)],
                where,
            )
            for name, where in (("covered", covered), ("interior", interior), ("edge", edge))
        }
        for fmt in ("exr", "png")
    }
    report["passthrough_vs_infinite_covered"] = padding_difference
    if not in_domain:
        report["outcomes"] = [OUT_OF_DOMAIN]
        return report

    # The controls qualify first.
    for name, counts in (
        ("documentMap/normal", controls["documentMap/normal"]["covered_differing"]),
        ("meshMap/normal_base", controls["meshMap/normal_base"]["covered_differing"]),
    ):
        require(not any(counts), f"the {name} control does not qualify: {counts} covered texels")
    # Then the repeats and r1 = r2 on covered texels, and decision 293's uncovered `infinite`.
    for key, counts in report["stability"].items():
        require(not any(counts["covered"].values()), f"covered {key} texels are not stable")
        if key.endswith("-infinite"):
            require(not any(counts["uncovered"].values()), f"uncovered {key} texels unstable")
    report["uncovered_passthrough"] = {
        key: counts["uncovered"]
        for key, counts in report["stability"].items()
        if key.endswith("-passthrough")
    }
    native_normal = {"exr": predicted["n.exr"], "png": predicted["n.png"]}
    # Painter's covered `passthrough` meets the native `infinite` prediction only where it
    # equals Painter's covered `infinite`; otherwise the prediction is not applied to it.
    report["passthrough_vs_prediction_covered"] = {
        fmt: (
            {
                "compared": True,
                "covered_differing": differing(
                    painter[(fmt, "passthrough")][("r1", 0)], native_normal[fmt], covered
                ),
            }
            if padding_difference[fmt]["covered"] == 0
            else {
                "compared": False,
                "reason": "covered passthrough differs from covered infinite",
            }
        )
        for fmt in ("exr", "png")
    }
    # H0: `infinite` only, interior and edge apart.
    h0 = {
        fmt: {
            "interior": differing(
                painter[(fmt, "infinite")][("r1", 0)], native_normal[fmt], interior
            ),
            "edge": differing(painter[(fmt, "infinite")][("r1", 0)], native_normal[fmt], edge),
        }
        for fmt in ("exr", "png")
    }
    report["h0_infinite"] = h0
    if any(h0[fmt]["interior"] for fmt in h0):
        outcomes = [INTERIOR_VOID]
    elif any(h0[fmt]["edge"] for fmt in h0):
        outcomes = [EDGE_REFUTED]
    else:
        outcomes = [CONSISTENT]
    if any(v["covered"] for v in padding_difference.values()):
        outcomes.append(PASSTHROUGH_DIFFERS)
    report["outcomes"] = outcomes
    return report


def store_readers(store: OracleStore) -> tuple[ReadRecord, ReadBlob]:
    """The real store's readers: the Legacy receipt checks, joins resolved before any load."""

    def read_record(
        manifest: dict[str, Any], authored: dict[str, Any]
    ) -> tuple[dict[str, Any], bytes]:
        record, record_bytes, _, _, current = _receipt_data(manifest, store)
        _validate_receipt_record(record, manifest, authored, store, current)
        return record, record_bytes

    def read_blob(ref: dict[str, Any]) -> Path:
        require(load_oracle(store, ref) is not None, "admitted blob unavailable")
        return store.blob_path(ref["sha256"])

    return read_record, read_blob


def qualify(
    manifest_path: Path, receipt_path: Path, receipt_sha256: str, out_dir: Path
) -> dict[str, Any]:
    """The real entry: the native receipt must be the coordinator-frozen file (`receipt_sha256`)
    before and after `normal_empty_height_native.verify_receipt` verifies it against the native
    outputs under `out_dir`; then the gate runs over the located private store and the frozen
    texel classes."""
    from tools.parity.tier0_semantics.normal_empty_height_native import verify_receipt

    require(hex64(receipt_sha256), "frozen native receipt digest")
    require(sha256(receipt_path.read_bytes()) == receipt_sha256, "native receipt is not frozen")
    prediction = cast(NativePrediction, verify_receipt(receipt_path, out_dir))
    require(sha256(receipt_path.read_bytes()) == receipt_sha256, "native receipt changed")
    store = locate()
    require(store is not None, "store unavailable")
    assert store is not None
    read_record, read_blob = store_readers(store)
    report = gate_seam(
        json.loads(manifest_path.read_bytes()),
        read_record,
        read_blob,
        prediction,
        fixed_mask.frozen_classes(),
    )
    report["native_receipt_sha256"] = receipt_sha256
    return report
