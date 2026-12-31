"""Observed default colour spaces of bitmap sources (`python/uzpainter_facade/bitmap_defaults.py`).

The images are made here; no installed program is needed.
"""

from __future__ import annotations

import os
import struct
import sys
import zlib
from pathlib import Path

import numpy as np
import pytest

from tests.python.conftest import REPO_ROOT, Run
from tools.images import png

sys.path.insert(0, str(REPO_ROOT / "python"))
from uzpainter_facade import bitmap_defaults as bd

# The reference program's shipped config, where the variable names one; hashed by the facade, never
# copied. Without it the tests that need it skip.
REFERENCE_OCIO_CONFIG = Path(os.environ.get("UZP_REFERENCE_OCIO_CONFIG", "not-named.ocio"))


def image(*, grey: bool = False) -> bytes:
    """A 256 x 256 px 16-bit PNG of `tools.images.png`, RGB or grey."""
    return png.encode(np.zeros((256, 256) if grey else (256, 256, 3), dtype=np.uint16), 16)


def chunk(kind: bytes, body: bytes) -> bytes:
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))


def test_describe_png_is_strict() -> None:
    data = image()
    described = bd.describe_png(data)
    assert described == bd.PngDescriptor(
        256, 256, 16, 2, 0, 0, 0, ("IHDR", "IDAT", "IEND"), scanlines_verified=True
    )
    grey = bd.describe_png(image(grey=True))
    assert grey is not None and grey.color_type == 0
    ihdr_end = 8 + 12 + 13
    with_iccp = data[:ihdr_end] + chunk(b"iCCP", b"x\x00\x00") + data[ihdr_end:]
    iccp = bd.describe_png(with_iccp)
    assert iccp is not None and iccp.chunks == ("IHDR", "iCCP", "IDAT", "IEND")
    broken = bytearray(data)
    broken[ihdr_end - 1] ^= 0xFF  # the IHDR CRC
    assert bd.describe_png(bytes(broken)) is None
    assert bd.describe_png(data[:-12]) is None  # no IEND
    assert bd.describe_png(data[:-12] + chunk(b"IEND", b"x")) is None  # IEND with a payload
    assert bd.describe_png(b"not a png") is None
    # Valid chunks and CRCs, but not the expected scanlines: never the observed domain.
    head, idat = data[:ihdr_end], zlib.decompress(data[ihdr_end + 8 : -16])
    tail = chunk(b"IEND", b"")
    variants = {
        "corrupt zlib": bytes([0x78, 0x9C]) + bytes([0xFF]) * 40,
        "trailing data": zlib.compress(idat) + bytes([0]),
        "short stream": zlib.compress(idat[:-1]),
        "filter byte 5": zlib.compress(bytes([5]) + idat[1:]),
    }
    context = bd.DefaultContext(
        "legacy", None, "pbr-metallic-roughness-alpha-blend", "BaseColor", "sRGB8"
    )
    for label, stream in variants.items():
        variant = bd.describe_png(head + chunk(b"IDAT", stream) + tail)
        assert variant is not None and not variant.scanlines_verified, label
        assert bd.lookup(context, variant) is None, label
    rebuilt = bd.describe_png(head + chunk(b"IDAT", zlib.compress(idat)) + tail)
    assert rebuilt is not None and rebuilt.scanlines_verified


def test_lookup_hits_only_the_exact_observed_context() -> None:
    rgb = bd.describe_png(image())
    grey = bd.describe_png(image(grey=True))
    legacy = bd.DefaultContext(
        "legacy", None, "pbr-metallic-roughness-alpha-blend", "BaseColor", "sRGB8"
    )
    ocio = bd.DefaultContext("ocio", bd.REFERENCE_OCIO_CONFIG_SHA256, "default", "Height", "L16F")
    hit = bd.lookup(legacy, rgb)
    assert hit is not None and bd.native_tag(hit, "legacy") == f"{hit.kind}.{hit.name}"
    assert bd.lookup(ocio, grey) is not None
    misses = [
        (legacy, grey),  # a grey bitmap on BaseColor: not observed here
        (bd.DefaultContext("legacy", None, "default", "BaseColor", "sRGB8"), rgb),  # template
        (bd.DefaultContext("ocio", "0" * 64, "default", "Height", "L16F"), grey),  # config
        (
            bd.DefaultContext(
                "legacy", None, "pbr-metallic-roughness-alpha-blend", "BaseColor", "RGB8"
            ),
            rgb,
        ),
        (legacy, None),
    ]
    for context, descriptor in misses:
        assert bd.lookup(context, descriptor) is None
    eight_bit = bd.PngDescriptor(256, 256, 8, 2, 0, 0, 0, ("IHDR", "IDAT", "IEND"), True)
    interlaced = bd.PngDescriptor(256, 256, 16, 2, 0, 0, 1, ("IHDR", "IDAT", "IEND"), True)
    for descriptor in (eight_bit, interlaced):
        assert bd.lookup(legacy, descriptor) is None
    assert bd.native_tag(bd.SpaceIdentity("str", "sRGB"), "ocio") == "OcioColorSpace.sRGB"
    assert bd.native_tag(bd.SpaceIdentity("str", "sRGB"), "legacy") == "sRGB"
    assert bd.native_tag(bd.SpaceIdentity("str", "Rec709"), "ocio") == "Rec709"
    assert bd.native_tag(bd.SpaceIdentity("DataColorSpace", "Data"), "ocio") == "Data"


OCIO_STRING_ROUNDTRIP = """
import os
os.environ.pop('PAINTER_ACE_CONFIG', None)
os.environ['OCIO'] = CONFIG
stack = create(128)
os.environ.pop('OCIO', None)
image = resource.import_project_resource(WORK + '/rgb8.png', resource.Usage.TEXTURE)
node = ls.insert_fill(top(stack))
node.active_channels = {CT.BaseColor}
node.set_source(CT.BaseColor, image.identifier())
native_node = uzpainter_native.layerstack.get_root_layer_nodes(
    uzpainter_native.textureset.get_active_stack())[0]

def read():
    space = node.get_source(CT.BaseColor).get_color_space()
    return [type(space).__name__, space if isinstance(space, str) else space.name,
            native_node.get_source(CT.BaseColor).get_color_space()]

out = {}
node.get_source(CT.BaseColor).set_color_space("sRGB")
out["string"] = read()
node.get_source(CT.BaseColor).set_color_space(cm.GenericColorSpace.sRGB)
out["generic"] = read()
node.get_source(CT.BaseColor).set_color_space("sRGB")
project.save_as(WORK + "/ocio-string.spp")
project.close()
project.open(WORK + "/ocio-string.spp")
node = ls.get_root_layer_nodes(ts.get_active_stack())[0]
native_node = uzpainter_native.layerstack.get_root_layer_nodes(
    uzpainter_native.textureset.get_active_stack())[0]
out["reopened"] = read()
project.close()
result = out
"""


def test_ocio_configuration_string_keeps_its_identity(facade: Run, tmp_path: Path) -> None:
    """Under the pinned OCIO profile, the configuration string "sRGB" and GenericColorSpace.sRGB
    are bound with different native tags (the qualified one evaluates as the plain one; the
    evaluator test checks that) and each reads back as itself, also after save and reopen. Authored
    8-bit RGB bitmap at the texture set's size (the Session O domain, decision 190)."""
    if not REFERENCE_OCIO_CONFIG.is_file():
        pytest.skip("the reference program's shipped OCIO config is not installed on this machine")
    codes = np.arange(128 * 128 * 3, dtype=np.int64).reshape(128, 128, 3) % 256
    (tmp_path / "rgb8.png").write_bytes(png.encode(codes, 8))
    report = facade(f"CONFIG = {str(REFERENCE_OCIO_CONFIG)!r}\n" + OCIO_STRING_ROUNDTRIP)
    assert report["status"] == "ok", (report.get("error") or {}).get("message")
    assert report["result"] == {
        "string": ["str", "sRGB", "OcioColorSpace.sRGB"],
        "generic": ["GenericColorSpace", "sRGB", "sRGB"],
        "reopened": ["str", "sRGB", "OcioColorSpace.sRGB"],
    }


CORRUPT_DESCRIPTORS = """
from uzpainter_facade import resource as facade_resource
native_resource = uzpainter_native.resource
metadata = uzpainter_native.project.Metadata(facade_resource.RESOURCE_METADATA)
key = facade_resource.DESCRIPTOR_KEY
create(128)
image = resource.import_project_resource(WORK + '/rgb8.png', resource.Usage.TEXTURE)
import hashlib
sha = hashlib.sha256(open(WORK + '/rgb8.png', 'rb').read()).hexdigest()
good = metadata.get(key)
record = dict(good[sha])
corruptions = {
    "not_a_map": "corrupt",
    "chunks_string": {**good, sha: {**record, "chunks": "IHDRIDATIEND"}},
    "chunks_dict": {**good, sha: {**record, "chunks": {"IHDR": 0, "IDAT": 1, "IEND": 2}}},
}
node = ls.insert_fill(top(ts.get_active_stack()))
out = {"recorded": sorted(good) == [sha]}
for case, value in corruptions.items():
    metadata.set(key, value)
    before = uzpainter_native.project.revision()
    held = len(native_resource.list_project_resources())
    out[case] = {
        "set_source": raises(node.set_source, CT.BaseColor, image.identifier()),
        "inactive": CT.BaseColor not in node.active_channels,
        "import": raises(resource.import_project_resource, WORK + '/other.png',
                         resource.Usage.TEXTURE),
        "no_new_resource": len(native_resource.list_project_resources()) == held,
        "unchanged": uzpainter_native.project.revision() == before,
    }
metadata.set(key, good)
node.set_source(CT.BaseColor, image.identifier())
out["restored"] = CT.BaseColor in node.active_channels
project.close()
result = out
"""


def test_corrupt_descriptor_map_refuses_before_any_change(facade: Run, tmp_path: Path) -> None:
    """A stored descriptor map that is no map, or a record whose chunks are a string or a mapping
    (which would pass a per-item check after conversion), is an error, never a miss: `set_source`
    refuses before its implicit channel activation, and an import refuses before the native import
    (no new resource, no new revision). A valid map binds again afterwards."""
    codes = np.arange(128 * 128 * 3, dtype=np.int64).reshape(128, 128, 3) % 256
    (tmp_path / "rgb8.png").write_bytes(png.encode(codes, 8))
    (tmp_path / "other.png").write_bytes(png.encode((codes + 1) % 256, 8))
    report = facade(CORRUPT_DESCRIPTORS)
    assert report["status"] == "ok", (report.get("error") or {}).get("message")
    result = report["result"]
    assert result.pop("recorded") is True
    assert result.pop("restored") is True
    for case, outcome in result.items():
        for call in ("set_source", "import"):
            assert outcome[call] is not None and outcome[call].startswith("ValueError: "), (
                case,
                call,
                outcome[call],
            )
        assert outcome["inactive"] and outcome["no_new_resource"] and outcome["unchanged"], case
