"""`uzpainter_native.diagnostics.review_paint` (`src/review/REVIEW.md`; task phase6_paint-review):
the numbers per region of the ID map, how much of each layer shows, and the contact sheet.

The masks are halves and quarters of the sheet, so every share is known. CPU only."""

from __future__ import annotations

import itertools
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
review = uzpainter_native.diagnostics.review_paint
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


Image = npt.NDArray[np.uint8]
Plane = npt.NDArray[np.float32]
TEXELS = (0.0, 1.0, 3.0, 9.0, 27.0)
# The plane is 20 cm on a side.
CENTIMETRES = tuple(cm * SIZE / 20 for cm in (0.0, 0.1, 0.3, 1.0, 3.0))


def lightness(rgb: Image) -> Plane:
    lab = cv2.cvtColor(rgb.astype(np.float32) / 255, cv2.COLOR_RGB2Lab)
    return np.asarray(lab[..., 0], np.float32)


def inside(where: npt.NDArray[np.bool_]) -> npt.NDArray[np.bool_]:
    square = np.ones((17, 17), np.uint8)
    return np.asarray(cv2.erode(where.astype(np.uint8), square, borderValue=0) > 0)


def detail(planes: list[Plane], where: npt.NDArray[np.bool_], blurs: Any) -> list[float]:
    """The RMS between two blurs, 8 texels inside of `where`: the painters' `measure.py`."""
    out = []
    for finer, broader in itertools.pairwise(blurs):
        square = np.zeros(where.shape)
        for plane in planes:
            near, far = (
                cv2.GaussianBlur(plane, (0, 0), s) if s else plane for s in (finer, broader)
            )
            square += (near.astype(np.float64) - far) ** 2
        out.append(float(np.sqrt(square[inside(where)].mean())))
    return out


def test_the_detail_of_each_region_is_the_painters_measure(facade: Run, files: Path) -> None:
    """phase6_detail-in-the-review 1.1 and 1.2: four bands in texels, and in centimetres."""
    fine = np.random.default_rng(3).integers(0, 256, (SIZE, SIZE, 3), np.uint8)
    orm = np.asarray(cv2.GaussianBlur(fine, (0, 0), 1.5), np.uint8)
    bumps = np.full((SIZE, SIZE, 3), 255, np.uint8)
    bumps[..., :2] = 100 + fine[..., :2] // 5
    for name, image in (("BaseColor", fine), ("ORM", orm), ("Normal", bumps)):
        assert cv2.imwrite(str(files / f"maps/T_Plane_{name}.png"), image[..., ::-1])
    script = """
names = {"Red": "#FF0000", "Blue": "#0000FF"}
result = review(WORK + "/a", maps=WORK + "/maps", id_map=WORK + "/id.png", names=names)
"""
    report = ok(facade(SETUP + STACK + script))
    regions = {region["name"]: region for region in report["regions"]}
    normal = bumps.astype(np.float32) / 255 * 2 - 1
    slopes = [np.asarray(100 * normal[..., a] / normal[..., 2], np.float32) for a in (0, 1)]
    rough = np.asarray(orm[..., 1] / 2.55, np.float32)
    planes = {"lightness": [lightness(fine)], "roughness": [rough], "normal": slopes}
    left = np.zeros((SIZE, SIZE), bool)
    left[:, : SIZE // 2] = True
    for name, where in (("Red", left), ("Blue", ~left)):
        measured = regions[name]["detail"]
        assert measured["texels"] == int(inside(where).sum())
        assert measured["texel_cm"] == pytest.approx(20 / SIZE, abs=1e-4)
        for what, values in planes.items():
            texels, centimetres = (detail(values, where, s) for s in (TEXELS, CENTIMETRES))
            assert measured[what] == pytest.approx(texels, abs=0.02), what
            assert measured["cm"][what] == pytest.approx(centimetres, abs=0.02), what
        assert regions[name]["wet"] == pytest.approx((rough[where] < 25).mean(), abs=1e-3)
        assert "whole" not in measured


def test_a_narrow_region_is_also_measured_whole(facade: Run, files: Path) -> None:
    """A strip of 20 texels, 4 of them 8 inside: its neighbour's colour is not its detail."""
    ids, colour = (np.zeros((SIZE, SIZE, 3), np.uint8) for _ in range(2))
    ids[..., 2] = 255
    ids[:, 100:120] = (0, 255, 0)
    colour[:] = 240
    colour[::2, 100:120], colour[1::2, 100:120] = 70, 60
    small = np.full((64, 64, 3), (255, 128, 128), np.uint8)
    for name, image in (("strip", ids), ("maps/T_Plane_BaseColor", colour)):
        assert cv2.imwrite(str(files / f"{name}.png"), image)
    assert cv2.imwrite(str(files / "maps/T_Plane_Normal.png"), small)
    script = """
names = {"Strip": "#00FF00", "Rest": "#FF0000"}
result = review(WORK + "/a", maps=WORK + "/maps", id_map=WORK + "/strip.png", names=names)
"""
    report = ok(facade(SETUP + STACK + script))
    regions = {region["name"]: region["detail"] for region in report["regions"]}
    whole = regions["Strip"]["whole"]["lightness"]
    light = lightness(colour)
    assert whole[0] == pytest.approx((light[0, 110] - light[1, 110]) / 2, rel=0.03)
    assert len(whole) == 2 and "lightness" not in regions["Rest"].get("whole", {})
    # A map of 64 texels: 27 texels are too broad for it, and a tenth of a centimetre too fine.
    normal = regions["Rest"]["normal"], regions["Rest"]["cm"]["normal"]
    assert [[value is None for value in bands] for bands in normal] == [
        [False, False, False, True],
        [True, False, False, False],
    ]


def test_what_is_outside_the_accepted_ranges_is_named(facade: Run, files: Path) -> None:
    """1.3: by material, in the report and on the sheet."""
    script = """
names = {"Red": "#FF0000", "Blue": "#0000FF"}
flesh = {"roughness.p50": [0.1, 0.3], "roughness.p90": [0.1, 0.3], "detail.lightness.0": [1, 9]}
blue = {"metallic.p99": [1, 1], "no.such": [0, 1]}
materials = {"flesh": flesh, "Blue": blue, "horn": {"wet": [1, 1]}}
ranges = {"schema": "uzpainter/paint-ranges/1", "regions": {"Red": "flesh"}, "materials": materials}
common = {"maps": WORK + "/maps", "id_map": WORK + "/id.png", "names": names}
result = {"report": review(WORK + "/a", accepted=ranges, **common)}
result["plain"] = review(WORK + "/b", **common)
upside = {"flesh": {"wet": [2, 1]}}
wrong = [{}, {**ranges, "regions": {"Red": "none"}}, {**ranges, "materials": upside}]
result["refused"] = [raises(review, WORK + "/no", accepted=bad, **common) for bad in wrong]
result["refused"].append(raises(review, WORK + "/no", accepted=ranges))
"""
    result = ok(facade(SETUP + STACK + script))
    outside = [
        (each["region"], each["what"], each["value"], each["accepted"])
        for each in result["report"]["outside"]
    ]
    assert outside == [
        ("Blue", "no.such", None, [0.0, 1.0]),
        ("Red", "detail.lightness.0", 0.0, [1.0, 9.0]),
        ("Red", "roughness.p90", 0.4, [0.1, 0.3]),
    ]
    assert "outside" not in result["plain"]
    assert [message.partition(":")[0] for message in result["refused"]] == ["ValueError"] * 4
    # The second picture after the ID map: Red alone on the paper.
    sheet = pixels(files / "a/paint-review.png")[..., ::-1]
    red = sheet[8 : 8 + 256, 8 + 2 * 264 : 8 + 2 * 264 + 256]
    assert (red[:, : SIZE // 2] == (200, 100, 50)).all() and (red[:, SIZE // 2 :] == 24).all()


def test_the_maps_alone_are_reviewed_without_the_layers(facade: Run, files: Path) -> None:
    """phase6_quick-review 1.2: the same regions and first pictures, and no mask is read."""
    script = """
asked = {"maps": WORK + "/maps", "id_map": WORK + "/id.png"}
result = {"all": review(WORK + "/a", **asked), "quick": review(WORK + "/b", layers=False, **asked)}
result["refused"] = raises(review, WORK + "/no", layers=False)
"""
    result = ok(facade(SETUP + STACK + script))
    whole, quick = result["all"], result["quick"]
    assert whole["regions"] and quick["regions"] == whole["regions"]
    assert {"layers", "hidden"} & quick.keys() == set() and {"layers", "hidden"} <= whole.keys()
    assert json.loads((files / "b/paint-review.json").read_text(encoding="utf-8")) == quick
    sheets = [pixels(files / name / "paint-review.png") for name in "ab"]
    # The ID map and the four maps stand first in both.
    five = 8 + 5 * 264
    assert sheets[1].shape == (8 + 286, five, 3)
    np.testing.assert_array_equal(sheets[1][:286, : five - 8], sheets[0][:286, : five - 8])
    assert result["refused"].startswith("ValueError: without the layers a review needs")
    assert not (files / "no").exists()


# Groups inside groups, each with a mask, and siblings before and after them: what a mask may leave
# out depends on every group around it. One mask is blurred, which reads the whole sheet.
NESTED = """
def masked(node, *names, soft=False):
    node.add_mask(ls.MaskBackground.Black)
    at = ls.InsertPosition.inside_node(node, ls.NodeStack.Mask)
    for name in names:
        effect = ls.insert_fill(at)
        effect.set_source(None, image(name))
        if name != names[0]:
            effect.set_blending_mode(ls.BlendingMode.Multiply)
    if soft:
        starter = resource.ResourceID("starter_assets", "blur/blur")
        ls.insert_filter_effect(at, starter).get_source().set_parameters({"intensity": 6.0})
    return node

def group_of(at, name, *names):
    group = ls.insert_group(at)
    group.set_name(name)
    return masked(group, *names) if names else group

def inside(group):
    return ls.InsertPosition.inside_node(group, ls.NodeStack.Substack)

stack = production(mesh=MESH)
masked(fill_of(top(stack), "Under", "BaseColor"), "0.png")
outer = group_of(top(stack), "Outer", "half.png")
masked(fill_of(inside(outer), "First", "BaseColor"), "1.png", "2.png")
inner = group_of(inside(outer), "Inner", "3.png")
masked(fill_of(inside(inner), "Deep", "BaseColor"), "4.png", soft=True)
fill_of(inside(inner), "Plain", "Roughness")
none = group_of(inside(outer), "Empty", "none.png")
masked(fill_of(inside(none), "Lost", "BaseColor"), "0.png")
bare = group_of(inside(outer), "Bare")
masked(fill_of(inside(bare), "Last", "BaseColor"), "5.png")
other = group_of(top(stack), "Other", "2.png")
masked(fill_of(inside(other), "Over", "BaseColor"), "1.png", soft=True)
"""


@pytest.mark.parametrize("islands", ["whole", "triangle"])
def test_masks_in_groups_are_the_ones_of_the_compositor(
    facade: Run, files: Path, islands: str
) -> None:
    """phase6_quick-review 1.3: a review reads a mask only on the islands and where its groups let
    it show. Its numbers are those of the masks `material_views` evaluates whole."""
    rng = np.random.default_rng(12)
    for index in range(6):
        blocks = rng.integers(0, 3, (16, 16)).repeat(16, 0).repeat(16, 1)
        noise = rng.integers(0, 256, (SIZE, SIZE))
        mask = np.choose(blocks, [np.zeros_like(noise), noise, np.full_like(noise, 255)])
        assert cv2.imwrite(str(files / f"{index}.png"), mask.astype(np.uint8))
    assert cv2.imwrite(str(files / "none.png"), np.zeros((SIZE, SIZE), np.uint8))
    covered = np.ones((SIZE, SIZE), bool)
    mesh = "MESH = PLANE\n"
    if islands == "triangle":
        (files / "low.obj").write_text(
            "v 0 0 0\nv 20 0 0\nv 0 0 -20\nvt 0.1 0.1\nvt 0.9 0.1\nvt 0.1 0.9\nvn 0 1 0\n"
            "usemtl body\nf 1/1/1 2/2/1 3/3/1\n",
            encoding="utf-8",
        )
        mesh = 'MESH = WORK + "/low.obj"\n'
        centre = (np.arange(SIZE) + 0.5) / SIZE
        u, v = np.meshgrid(centre, 1 - centre)
        covered = (u > 0.1) & (v > 0.1) & (u + v < 1.0)
    before, _, _ = STACK.partition("stack = production()")
    script = """
review = uzpainter_native.diagnostics.review_paint
def paints(nodes):
    for node in nodes:
        if node.get_type() == ls.NodeType.GroupLayer:
            yield from paints(node.sub_layers())
        else:
            yield node
result = {"report": review(WORK + "/review"), "names": []}
for node in paints(ls.get_root_layer_nodes(stack)):
    values = uzpainter_native.diagnostics.material_views(node.uid())["mask"]["values"]
    with open(WORK + "/" + node.get_name() + ".mask", "wb") as file:
        file.write(values)
    result["names"].append(node.get_name())
"""
    result = ok(facade(SETUP + mesh + before + NESTED + script))
    layers = {layer["name"]: layer for layer in result["report"]["layers"]}
    assert list(layers) == result["names"] and len(layers) >= 7
    light: dict[str, Any] = {"BaseColor": 1.0, "SpecularRoughness": 1.0}
    for name in result["names"]:
        values = np.frombuffer((files / f"{name}.mask").read_bytes(), "<f4")
        mask = np.clip(values.reshape(SIZE, SIZE).astype(np.float64), 0, 1)[covered]
        assert layers[name]["share"] == pytest.approx(mask.mean(), abs=2e-3), name
        for channel, shown in layers[name]["channels"].items():
            if channel in light and mask.any():
                visible = (mask * light[channel]).sum() / mask.sum()
                assert shown == pytest.approx(visible, abs=2e-3), (name, channel)
        for channel in layers[name]["channels"].keys() & light.keys():
            light[channel] = light[channel] * (1 - mask)
    assert layers["Lost"]["share"] == 0.0 and layers["Lost"]["visible"] == 0.0
    assert min(layers[name]["share"] for name in ("First", "Deep", "Last", "Over")) > 0.02
