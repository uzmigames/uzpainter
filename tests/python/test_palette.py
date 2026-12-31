"""`uzpainter_native.layerstack.apply_palette` (`src/python/PALETTE.md`; task
phase6_color-variants): the colours of a project changed by the names of its groups and layers,
checked before anything changes.

CPU only. The expected colours come from the OKLab definition, computed here."""

from __future__ import annotations

import json
import math
from pathlib import Path
from typing import Any

import cv2
import numpy as np
import numpy.typing as npt
import pytest

from tests.python.conftest import Run
from tests.python.test_production_profile import SETUP, ok, pixels

# A group with two uniform layers, one lit, and an image; beside it a group with one layer.
STACK = """
from pathlib import Path
nls = uzpainter_native.layerstack
def srgb(*codes):
    return cm.Color(*[c / 255 for c in codes], color_space=cm.GenericColorSpace.sRGB)

def fill_of(at, name, **channels):
    fill = ls.insert_fill(at)
    fill.set_name(name)
    fill.active_channels = {CT.__members__[c] for c in channels}
    for channel, value in channels.items():
        fill.set_source(CT.__members__[channel], value)
    return fill

stack = production()
stack.add_channel(CT.Emissive, ts.ChannelFormat.sRGB8)
skin, horn = ls.insert_group(top(stack)), ls.insert_group(top(stack))
skin.set_name("Skin")
horn.set_name("Horn")
def inside(group):
    return ls.InsertPosition.inside_node(group, ls.NodeStack.Substack)
usage = resource.Usage.TEXTURE
tile = resource.import_project_resource(WORK + "/tile.png", usage, group="swatches").identifier()
fill_of(inside(skin), "Base", BaseColor=tile, Roughness=grey(0.4))
fill_of(inside(skin), "Blood", BaseColor=srgb(120, 20, 24))
fill_of(inside(skin), "Veins", BaseColor=srgb(96, 12, 20), Emissive=srgb(200, 40, 10))
fill_of(inside(skin), "Wet", Roughness=grey(0.1))
fill_of(inside(horn), "Bone", BaseColor=srgb(158, 136, 106))
apply = lambda **palette: nls.apply_palette({"schema": "uzpainter/palette/1", "name": "Abyss",
                                             **palette}).returned["palette"]

NAMES = {"EmissionColor": "Emissive", "SpecularRoughness": "Roughness"}
def layers():
    out = {}
    for group in ls.get_root_layer_nodes(stack):
        for layer in (group.sub_layers() if hasattr(group, "sub_layers") else []):
            entry = out[layer.get_name()] = {"opacity": {}, "visible": layer.is_visible()}
            for channel in layer.active_channels:
                name = str(channel).split(".")[-1]
                name = NAMES.get(name, name)
                source = layer.get_source(channel)
                if hasattr(source, "get_color"):
                    entry[name] = list(source.get_color().value)
                else:
                    entry[name] = source.resource_id.url().split("?")[0]
                entry["opacity"][name] = layer.get_opacity(channel)
    return out
"""

TILE = ((200, 60, 40), (90, 30, 60), (128, 128, 128), (0, 0, 0))
Color = tuple[float, float, float]


def decoded(v: float) -> float:
    return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4


def oklab(rgb: Color) -> Color:
    r, g, b = (decoded(v) for v in rgb)
    lms = (
        0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b,
        0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b,
        0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b,
    )
    x, y, z = (math.cbrt(v) for v in lms)
    return (
        0.2104542553 * x + 0.7936177850 * y - 0.0040720468 * z,
        1.9779984951 * x - 2.4285922050 * y + 0.4505937099 * z,
        0.0259040371 * x + 0.7827717662 * y - 0.8086757660 * z,
    )


def polar(rgb: Color) -> tuple[float, float, float]:
    """Lightness, chroma and hue in degrees."""
    lightness, a, b = oklab(rgb)
    return lightness, math.hypot(a, b), math.degrees(math.atan2(b, a))


def stored(*codes: int) -> list[float]:
    return pytest.approx([c / 255 for c in codes], abs=2e-4)  # type: ignore[return-value]


@pytest.fixture
def tile(tmp_path: Path) -> npt.NDArray[np.uint8]:
    """Four flat colours in the corners of a small image."""
    image = np.zeros((16, 16, 3), np.uint8)
    for i, colour in enumerate(TILE):
        image[8 * (i // 2) :, 8 * (i % 2) :] = colour
    assert cv2.imwrite(str(tmp_path / "tile.png"), image[..., ::-1])
    return image


@pytest.mark.usefixtures("tile")
def test_a_layer_takes_its_colour_light_and_opacity(facade: Run) -> None:
    """1.1: a colour replaces a colour or an image as `set_source` would, light goes to a layer that
    had none, and what the palette does not name stays. One transaction."""
    result = ok(
        facade(
            SETUP
            + STACK
            + """
fill_of(inside(horn), "By hand", BaseColor=srgb(56, 70, 60))
before, revision = layers(), uzpainter_native.project.revision()
report = apply(groups={"Skin": {"layers": {
    "Base": {"color": "#38463C"}, "Blood": {"color": [16, 104, 50], "emissive": "#0A8030"},
    "Veins": {"opacity": {"Emissive": 0.5}}, "Wet": {"opacity": 0.25, "visible": False}}}})
result = {"before": before, "after": layers(), "report": report,
          "steps": uzpainter_native.project.revision() - revision}
"""
        )
    )
    before, after = result["before"], result["after"]
    assert result["steps"] == 1
    assert after["Base"]["BaseColor"] == after["By hand"]["BaseColor"]
    assert after["Blood"]["BaseColor"] == stored(16, 104, 50)
    assert after["Blood"]["Emissive"] == stored(10, 128, 48)
    assert after["Veins"]["opacity"] == {"BaseColor": 1.0, "Emissive": 0.5}
    assert after["Wet"]["visible"] is False
    assert list(after["Wet"]["opacity"].values()) == [0.25]
    for name in ("Bone", "By hand"):
        assert after[name] == before[name]
    assert after["Veins"]["BaseColor"] == before["Veins"]["BaseColor"]
    assert result["report"]["changed"] == [
        {"layer": "Skin/Blood", "channels": ["BaseColor", "EmissionColor"]},
        {"layer": "Skin/Base", "channels": ["BaseColor"]},
    ]


def test_a_group_shifts_its_colours_and_images(
    facade: Run, tmp_path: Path, tile: npt.NDArray[np.uint8]
) -> None:
    """1.1: the hue turns, chroma and lightness follow their factors, in uniform colours and in
    each texel of an image; a grey stays grey. A layer's own entry and another group's `{}` win."""
    palette = {
        "schema": "uzpainter/palette/1",
        "name": "Abyss",
        "shift": {"hue": 90},
        "groups": {
            "Skin": {
                "shift": {"hue": 120, "chroma": 0.5, "lightness": 0.9},
                "layers": {"Blood": {"color": "#112233"}},
            },
            "Horn": {"shift": {}},
        },
    }
    (tmp_path / "abyss.json").write_text(json.dumps(palette), encoding="utf-8")
    result = ok(
        facade(
            SETUP
            + STACK
            + """
before = layers()
report = nls.apply_palette(Path(WORK) / "abyss.json").returned["palette"]
[made] = [r for r in uzpainter_native.resource.list_project_resources() if "tile_Abyss" in str(
    r.url())]
horn.set_visible(False)
for layer in skin.sub_layers():
    layer.set_visible(layer.get_name() == "Base")
write("out", name="basecolor", letters="RGB")
result = {"before": before, "after": layers(), "report": report}
"""
        )
    )
    before, after = result["before"], result["after"]
    assert after["Bone"] == before["Bone"]
    assert after["Blood"]["BaseColor"] == stored(0x11, 0x22, 0x33)
    assert after["Base"]["BaseColor"].endswith("/tile_Abyss")
    assert result["report"]["images"] == ["tile_Abyss"]

    def turned(old: Color, new: Color, tolerance: float) -> None:
        (l0, c0, h0), (l1, c1, h1) = polar(old), polar(new)
        assert l1 == pytest.approx(0.9 * l0, abs=tolerance)
        assert c1 == pytest.approx(0.5 * c0, abs=tolerance)
        if c1 > 0.03:
            assert (h1 - h0 - 120 + 180) % 360 - 180 == pytest.approx(0, abs=200 * tolerance)

    for channel in ("BaseColor", "Emissive"):
        turned(before["Veins"][channel], after["Veins"][channel], 0.002)
    shown = pixels(tmp_path / "out" / "map.png")[..., ::-1]
    for i, colour in enumerate(TILE):
        new = shown[64 + 128 * (i // 2), 64 + 128 * (i % 2)]
        r, g, b = (c / 255 for c in colour)
        turned((r, g, b), (new[0] / 255, new[1] / 255, new[2] / 255), 0.01)


@pytest.mark.usefixtures("tile")
def test_a_ramp_lights_a_layer_from_its_own_colours(facade: Run, tmp_path: Path) -> None:
    """1.1: `by: chroma` leaves the greys dark and lights the coloured texels; `image` puts another
    file, relative to the palette, in the layer."""
    glow = np.zeros((4, 4, 3), np.uint8)
    glow[..., 1] = 255
    (tmp_path / "files").mkdir()
    assert cv2.imwrite(str(tmp_path / "files" / "glow.png"), glow)
    ramp = {"by": "chroma", "ramp": [[0.05, "#000000"], [0.3, "#38F06E"]]}
    palette = {
        "schema": "uzpainter/palette/1",
        "name": "Abyss",
        "groups": {
            "Skin": {"layers": {"Base": {"emissive": ramp}}},
            "Horn": {"layers": {"Bone": {"emissive": {"image": "glow.png"}}}},
        },
    }
    (tmp_path / "files" / "abyss.json").write_text(json.dumps(palette), encoding="utf-8")
    result = ok(
        facade(
            SETUP
            + STACK
            + """
nls.apply_palette(WORK + "/files/abyss.json")
horn.set_visible(False)
for layer in skin.sub_layers():
    layer.set_visible(layer.get_name() == "Base")
write("out", name="emissive", letters="RGB")
result = layers()
"""
        )
    )
    assert result["Bone"]["Emissive"].endswith("/glow")
    assert result["Base"]["BaseColor"].endswith("/tile")
    shown = pixels(tmp_path / "out" / "map.png")[..., ::-1]
    corners = [shown[64 + 128 * (i // 2), 64 + 128 * (i % 2)].tolist() for i in range(4)]
    assert corners[0] == [0x38, 0xF0, 0x6E]  # a strong red
    assert corners[2] == corners[3] == [0, 0, 0]  # grey and black
    chroma = polar((90 / 255, 30 / 255, 60 / 255))[1] / 0.32
    expected = [round((chroma - 0.05) / 0.25 * v) for v in (0x38, 0xF0, 0x6E)]
    assert np.abs(np.subtract(corners[1], expected)).max() <= 1


@pytest.mark.usefixtures("tile")
def test_a_wrong_palette_changes_nothing_and_says_all_of_it(facade: Run) -> None:
    """1.1: every wrong name, value and file in one `ValueError`, and no revision."""
    result = ok(
        facade(
            SETUP
            + STACK
            + """
fill_of(inside(horn), "Bone", BaseColor=grey(0.2))
revision, before = uzpainter_native.project.revision(), layers()
wrong = raises(apply, groups={"Skim": {}, "Skin": {"tint": 1, "layers": {
    "Blod": {"color": "#000000"}, "Blood": {"color": "red"}, "Veins": {"glow": 2},
    "Base": {"color": {"image": "none.png"}}}}}, shift={"hue": 720})
fit = raises(apply, groups={"Skim": {}, "Horn": {"layers": {"Bone": {"color": "#000000"}}},
    "Skin": {"layers": {"Blod": {}, "Wet": {"color": "#000000"},
                        "Blood": {"opacity": {"Gloss": 1}}}}},
    layers={"Skin": {"color": "#000000"}})
others = [raises(nls.apply_palette, p) for p in (
    {}, {"schema": "uzpainter/palette/1", "name": "a/b"},
    {"schema": "uzpainter/palette/1", "name": "A", "texture_sets": {"Nobody": {}}})]
result = {"wrong": wrong, "fit": fit, "others": others,
          "same": uzpainter_native.project.revision() == revision and layers() == before}
"""
        )
    )
    assert result["same"]
    said: dict[str, Any] = {
        "wrong": ("Skin: unknown key 'tint'", "Blood.color: a colour is", "unknown key 'glow'"),
        "fit": ("Skim: no such group", "Skin/Blod: no such layer", "Horn/Bone: 2 of that name"),
    }
    said["wrong"] += ("none.png", "shift.hue: must be a number from -360 to 360")
    said["fit"] += ("Skin/Wet: the layer does not write BaseColor", "has no Gloss channel")
    said["fit"] += ("Skin: only a fill layer has a colour",)
    for case, parts in said.items():
        assert result[case].startswith("ValueError"), result[case]
        for part in parts:
            assert part in result[case], (part, result[case])
    assert 'schema: must be "uzpainter/palette/1"' in result["others"][0]
    assert "name: the name of the variant" in result["others"][1]
    assert "Nobody: no such texture set" in result["others"][2]
