"""`uzpainter.diagnostics.review_paint` (`src/review/REVIEW.md`; task phase6_paint-review): the
numbers per region of the ID map, how much of each layer shows, and the contact sheet.

The masks are halves and quarters of the sheet, so every share is known. CPU only."""

from __future__ import annotations

import json
from pathlib import Path
from typing import Any

import cv2
import numpy as np
import numpy.typing as npt
import pytest

from tests.python.conftest import Run
from tests.python.test_production_profile import SETUP, id_map, ok, pixels

SIZE = 256

# From the bottom: a base, a layer that the next one buries, a stain that only darkens, and a film
# at half opacity in a group over everything.
STACK = """
def image(name):
    usage = resource.Usage.TEXTURE
    return resource.import_project_resource(WORK + "/" + name, usage).identifier()

def fill_of(at, name, *channels, mask=None):
    fill = ls.insert_fill(at)
    fill.set_name(name)
    fill.active_channels = {CT.__members__[c] for c in channels}
    if mask:
        fill.add_mask(ls.MaskBackground.Black)
        effect = ls.insert_fill(ls.InsertPosition.inside_node(fill, ls.NodeStack.Mask))
        effect.set_source(None, image(mask))
    return fill

stack = production()
fill_of(top(stack), "Base", "BaseColor", "Roughness")
fill_of(top(stack), "Buried", "BaseColor", mask="half.png")
fill_of(top(stack), "Plate", "BaseColor", mask="half.png")
stain = fill_of(top(stack), "Stain", "BaseColor", mask="quarter.png")
stain.set_blending_mode(ls.BlendingMode.Multiply, CT.BaseColor)
group = ls.insert_group(top(stack))
group.set_name("Glaze")
group.set_opacity(0.5, CT.BaseColor)
fill_of(ls.InsertPosition.inside_node(group, ls.NodeStack.Substack), "Film", "BaseColor")
off = fill_of(top(stack), "Off", "BaseColor")
off.set_visible(False)
review = uzpainter.diagnostics.review_paint
"""


def halves(left: tuple[int, ...], right: tuple[int, ...]) -> npt.NDArray[np.uint8]:
    """An image of one RGB colour left of the middle and another right of it."""
    image = np.zeros((SIZE, SIZE, 3), np.uint8)
    image[:, : SIZE // 2], image[:, SIZE // 2 :] = left, right
    return image


@pytest.fixture
def files(tmp_path: Path) -> Path:
    id_map(tmp_path)
    for name, width in (("half", SIZE // 2), ("quarter", SIZE // 4)):
        mask = np.zeros((SIZE, SIZE), np.uint8)
        mask[:, :width] = 255
        assert cv2.imwrite(str(tmp_path / f"{name}.png"), mask)
    maps = tmp_path / "maps"
    maps.mkdir()
    orm = halves((255, 51, 0), (255, 204, 255))
    orm[: SIZE // 4, : SIZE // 2, 1] = 102  # a quarter of the red region is rougher
    emissive = halves((0, 0, 0), (0, 0, 0))
    emissive[: SIZE // 2, SIZE // 2 :] = (255, 128, 0)
    for name, image in (
        ("BaseColor", halves((200, 100, 50), (10, 20, 40))),
        ("ORM", orm),
        ("Emissive", emissive),
        ("Normal", halves((128, 128, 255), (128, 128, 255))),
    ):
        assert cv2.imwrite(str(maps / f"T_Plane_{name}.png"), image[..., ::-1])
    return tmp_path


def test_each_layer_has_the_share_that_shows(facade: Run, files: Path) -> None:
    report = ok(facade(SETUP + STACK + 'result = review(WORK + "/review")'))
    layers = {layer["name"]: layer for layer in report["layers"]}
    # Top first, without what is not visible; the project's own empty "Layer 1" is at the bottom.
    assert list(layers) == ["Film", "Stain", "Plate", "Buried", "Base", "Layer 1"]
    assert layers["Film"]["group"] == "Glaze"
    shares = {name: (layer["share"], layer["visible"]) for name, layer in layers.items()}
    assert {name: shares[name] for name in ("Film", "Stain", "Plate", "Buried", "Base")} == {
        "Film": (1.0, 1.0),
        "Stain": (0.25, 0.5),
        "Plate": (0.5, 0.5),  # the stain darkens it and hides nothing
        "Buried": (0.5, 0.0),
        "Base": (1.0, 1.0),
    }
    assert layers["Base"]["channels"] == {"BaseColor": 0.25, "SpecularRoughness": 1.0}
    assert layers["Buried"]["covered_by"] == [
        {"name": "Plate", "share": 1.0},
        {"name": "Film", "share": 0.5},
    ]
    assert layers["Plate"]["covered_by"] == [{"name": "Film", "share": 0.5}]
    assert "Buried" in report["hidden"] and "Plate" not in report["hidden"]
    assert "regions" not in report  # the set has no ID map
    written = json.loads((files / "review/paint-review.json").read_text(encoding="utf-8"))
    assert written == report


def test_the_maps_are_measured_in_each_region(facade: Run, files: Path) -> None:
    script = """
names = {"Red": "#FF0000", "Blue": "#0000FF"}
result = {"named": review(WORK + "/a", maps=WORK + "/maps", id_map=WORK + "/id.png", names=names)}
bind("ID", "id.png")
result["baked"] = review(WORK + "/b", maps=WORK + "/maps")["regions"]
result["refused"] = [raises(review, WORK + "/no", **bad) for bad in (
    {"maps": WORK + "/none"}, {"names": {"Red": "red"}}, {"id_map": WORK + "/none.png"})]
result["written"] = os.path.exists(WORK + "/no")
"""
    result = ok(facade("import os\n" + SETUP + STACK + script))
    regions: dict[str, Any] = {region["name"]: region for region in result["named"]["regions"]}
    red, blue = regions["Red"], regions["Blue"]
    assert (red["id"], red["texels"], red["share"]) == ("#FF0000", SIZE * SIZE // 2, 0.5)
    assert (red["colour"], blue["colour"]) == ("#C86432", "#0A1428")
    assert red["value"] == {"p5": 0.784, "p50": 0.784, "p95": 0.784}
    assert red["saturation"] == {"p50": 0.75, "p90": 0.75}
    assert red["roughness"] == {"p10": 0.2, "p50": 0.2, "p90": 0.4}
    assert (red["metallic"]["p99"], blue["metallic"]["p99"]) == (0.0, 1.0)
    assert red["glow"] == {"p99": 0.0, "share": 0.0}
    assert blue["glow"] == {"p99": 1.0, "share": 0.5}
    # Without names, each colour of the set's own ID map is a region.
    unnamed = [{**region, "name": region["id"]} for region in (blue, red)]
    assert sorted(result["baked"], key=lambda region: str(region["id"])) == unnamed
    assert result["refused"][0].startswith("ValueError: there is no folder")
    assert "is not a colour like" in result["refused"][1]
    assert result["refused"][2].startswith("ValueError: cannot read")
    assert result["written"] is False


def test_the_sheet_shows_what_is_hidden_in_red(facade: Run, files: Path) -> None:
    script = 'result = review(WORK + "/a", maps=WORK + "/maps", id_map=WORK + "/id.png")'
    ok(facade(SETUP + STACK + script))
    sheet = pixels(files / "a/paint-review.png")[..., ::-1]
    # The ID map, four maps and six layers, eight in a row, each with its name under it.
    assert sheet.shape == (2 * (256 + 22 + 8) + 8, 8 * (256 + 8) + 8, 3)

    def picture(index: int) -> npt.NDArray[np.uint8]:
        top, left = 8 + index // 8 * 286, 8 + index % 8 * 264
        return np.asarray(sheet[top : top + 256, left : left + 256])

    np.testing.assert_array_equal(picture(0), pixels(files / "id.png")[..., ::-1])
    np.testing.assert_array_equal(
        picture(1), pixels(files / "maps/T_Plane_BaseColor.png")[..., ::-1]
    )
    film, stain, plate, buried = (picture(5 + i) for i in range(4))
    assert (film == 255).all()
    np.testing.assert_array_equal(buried, halves((255, 0, 0), (0, 0, 0)))
    np.testing.assert_array_equal(plate, halves((255, 128, 128), (0, 0, 0)))
    assert (stain[:, :64] == (255, 128, 128)).all() and (stain[:, 64:] == 0).all()
    label = sheet[8 + 256 : 8 + 256 + 22, 8 : 8 + 256]
    assert label.max() > 150 and label.min() == 24
