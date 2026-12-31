"""The paint a material of the Assets3D library needs from the production profile (decision 435):
the three cloud grunges, the crackle, the Ambient Occlusion generator and the Blur filter of a
mask. A script asks for them by the reference program's names; UzPainter answers with patterns and
rules of its own, lists every use as `uncertified` in the export receipt and refuses them in a
project of an exact profile.

CPU only. Expected values are UzmiGames' own; nothing here states a reference output."""

from __future__ import annotations

from pathlib import Path
from typing import Any

import cv2
import numpy as np
import pytest

from tests.python.conftest import Run
from tests.python.test_production_profile import SETUP, ok, pixels, receipt_of

Image = np.ndarray[Any, Any]
# The levels the materials set over each cloud (Assets3D SmartMaterials/*/material.json).
CLOUDS = {
    "noise_clouds_1": (0.45, 0.62),
    "noise_clouds_2": (0.47, 0.64),
    "noise_clouds_3": (0.50, 0.75),
}
# A 16-bit roughness whose texels are the mask of the top layer, and what a material puts in it.
PAINT = (
    SETUP
    + """
from uzpainter import levels as lv

def masked(resolution=256):
    stack = production(resolution)
    stack.edit_channel(CT.Roughness, ts.ChannelFormat.L16)
    fill, at = white_over_black(stack)
    return stack, fill, at

def sheet(folder, log2=8):
    channel = {"destChannel": "L", "srcChannel": "L", "srcMapType": "documentMap",
               "srcMapName": "roughness"}
    files = export.export_project_textures({
        "exportShaderParams": False, "exportPath": WORK + "/" + folder, "defaultExportPreset": "p",
        "exportPresets": [{"name": "p", "maps": [{"fileName": "map", "channels": [channel]}]}],
        "exportList": [{"rootPath": ts.all_texture_sets()[0].name()}],
        "exportParameters": [{"parameters": {"fileFormat": "png", "bitDepth": "16",
                                             "sizeLog2": log2, "paddingAlgorithm": "passthrough",
                                             "dithering": False}}]})
    assert files.status == export.ExportStatus.Success, files.message
    return uzpainter_native.jobs.list()[-1].wait()["receipt"]

def grunge(at, name, scale=None):
    fill = ls.insert_fill(at)
    fill.set_source(None, resource.search(name)[0].identifier())
    if scale is not None:
        fill.set_projection_mode(ls.ProjectionMode.Triplanar)
        p = fill.get_projection_parameters()
        p.uv_transformation.scale = [scale, scale]
        fill.set_projection_parameters(p)
    return fill

def picture(at, name):
    fill = ls.insert_fill(at)
    image = resource.import_project_resource(WORK + "/" + name, resource.Usage.TEXTURE)
    fill.set_source(None, image.identifier())
    return fill

def cut(at, low, high):
    node = ls.insert_levels_effect(at)
    node.set_parameters(lv.LevelsParamsMono(input_min=low, input_max=high, clamp=True))
    return node

STARTER = {"blur": resource.ResourceID("starter_assets", "blur/blur"),
           "occlusion": resource.ResourceID(
               context="starter_assets", name="mg_ambient_occlusion/mg_ambient_occlusion")}

def blur(at, intensity):
    node = ls.insert_filter_effect(at, STARTER["blur"])
    node.get_source().set_parameters({"intensity": intensity})
    return node
"""
)


def codes(path: Path) -> Image:
    """The 16-bit codes of an exported mask."""
    image = pixels(path / "map.png")
    assert image.dtype == np.uint16 and image.ndim == 2
    return image.astype(np.int64)


def gaussian(values: Image, intensity: float) -> Image:
    """The stated rule: sigma = intensity / 512 of the side, cut at 3 sigma, summing to 1, on a
    sheet that repeats."""
    out = values.astype(np.float64)
    for axis in (0, 1):
        sigma = intensity * values.shape[axis] / 512
        reach = int(np.ceil(3 * sigma))
        weights = np.exp(-0.5 * (np.arange(-reach, reach + 1) / sigma) ** 2)
        steps = zip(range(-reach, reach + 1), weights / weights.sum(), strict=True)
        out = sum((w * np.roll(out, k, axis) for k, w in steps), np.zeros(values.shape))
    return out


def cut(values: Image, low: float, high: float) -> Image:
    return np.clip((values / 65535 - low) / (high - low), 0, 1) * 65535


def uses(receipt: str) -> set[str]:
    return {use["what"] for use in receipt_of(receipt)["uncertified"]}


@pytest.mark.parametrize("name", list(CLOUDS))
def test_a_cloud_tiles_and_its_levels_select_a_fair_share(
    facade: Run, tmp_path: Path, name: str
) -> None:
    low, high = CLOUDS[name]
    result = ok(
        facade(
            PAINT
            + f"""
stack, fill, at = masked(512)
cloud = grunge(at, {name!r})
result = {{"receipt": sheet("uv", 9)}}
levels = cut(ls.InsertPosition.inside_node(fill, ls.NodeStack.Mask), {low}, {high})
sheet("uv-cut", 9)
cloud.set_projection_mode(ls.ProjectionMode.Triplanar)
for folder, scale in (("tri-cut", 1), ("two-cut", 2)):
    p = cloud.get_projection_parameters()
    p.uv_transformation.scale = [scale, scale]
    cloud.set_projection_parameters(p)
    sheet(folder, 9)
"""
        )
    )
    plain = codes(tmp_path / "uv") / 65535
    # No seam: the first and the last row and column differ as any two neighbours do.
    for axis in (0, 1):
        inner = np.abs(np.diff(plain, axis=axis)).mean()
        border = np.abs(np.take(plain, 0, axis) - np.take(plain, -1, axis)).mean()
        assert border < 1.5 * inner
    assert abs(np.median(plain) - 0.5) < 0.03 and 0.08 < plain.std() < 0.30
    # The levels select a quarter to just over a half, with soft borders, in every projection.
    for folder in ("uv-cut", "tri-cut", "two-cut"):
        selected = codes(tmp_path / folder) / 65535
        assert 0.25 < selected.mean() < 0.55, folder
        assert ((selected > 0.02) & (selected < 0.98)).mean() > 0.15, folder
    two = codes(tmp_path / "two-cut") / 65535
    assert np.abs(two[:, :256] - two[:, 256:]).mean() < 0.01
    pattern = {"1": "drift-mottle", "2": "curdle-mottle", "3": "ridge-mottle"}[name[-1]]
    assert f"UzPainter's own grunge '{pattern}'" in uses(result["receipt"])


def test_the_clouds_are_three_images_the_same_in_every_process(facade: Run, tmp_path: Path) -> None:
    script = """
stack, fill, at = masked()
for name in ("noise_clouds_1", "noise_clouds_2", "noise_clouds_3"):
    node = grunge(at, name)
    sheet(FOLDER + name)
    ls.delete_node(node)
"""
    for folder in ("a-", "b-"):
        ok(facade(PAINT + f"FOLDER = {folder!r}\n" + script))
    images = []
    for name in CLOUDS:
        images.append(codes(tmp_path / f"a-{name}"))
        np.testing.assert_array_equal(images[-1], codes(tmp_path / f"b-{name}"))
    correlation = np.corrcoef([image.ravel() for image in images])
    assert np.abs(correlation[np.triu_indices(3, 1)]).max() < 0.3


def test_the_crackle_selects_thin_cracks_and_its_inverse_the_cells(
    facade: Run, tmp_path: Path
) -> None:
    """`cracks_leather`: bright cracks. The levels a material sets over it select them; levels whose
    output runs from 1 to 0 select the cells between them."""
    result = ok(
        facade(
            PAINT
            + """
stack, fill, at = masked(1024)
crackle = grunge(at, "cracks_leather")
result = {"receipt": sheet("uv", 10)}
crackle.set_projection_mode(ls.ProjectionMode.Triplanar)
node = cut(at, 0.5, 0.68)
sheet("cracks", 10)
node.set_parameters(lv.LevelsParamsMono(input_min=0.3, input_max=0.7, output_min=1.0,
                                        output_max=0.0, clamp=True))
sheet("cells", 10)
"""
        )
    )
    plain = codes(tmp_path / "uv") / 65535
    # No seam: the step over the border is the size of the steps beside it. The sheet's mean says
    # nothing here, for a crack may run along the border.
    for axis in (0, 1):
        steps = np.abs(np.roll(plain, -1, axis) - plain).mean(1 - axis)
        assert abs(steps[-1] / np.concatenate([steps[-4:-1], steps[:3]]).mean() - 1) < 0.15
    cracks, cells = (codes(tmp_path / folder) / 65535 for folder in ("cracks", "cells"))
    assert 0.08 < cracks.mean() < 0.22 and cells.mean() > 0.55
    # A crack is a line: a texel 20 from one is hardly ever in another part of the same.
    core = cracks > 0.5
    assert cv2.erode(core.astype(np.uint8), np.ones((21, 21), np.uint8)).mean() < 0.002
    # And the net parts the sheet into cells rather than into specks.
    apart, _, stats, _ = cv2.connectedComponentsWithStats((cracks < 0.1).astype(np.uint8))
    assert apart > 20 and np.sort(stats[1:, cv2.CC_STAT_AREA])[-20:].min() > 400
    assert np.corrcoef(cracks.ravel(), cells.ravel())[0, 1] < -0.6
    assert "UzPainter's own grunge 'crackle-net'" in uses(result["receipt"])


def test_the_occlusion_generator_gives_the_map_and_its_inverse(facade: Run, tmp_path: Path) -> None:
    """The codes of a 16-bit map of the set's size come out as they are, or as 65535 - c under one
    invert; an 8-bit code c counts as 257 c; a smaller map is resampled; balance and contrast follow
    the stated line."""
    deep = np.random.default_rng(435).integers(0, 65536, (256, 256), np.uint16)
    deep[0, :4] = (0, 1, 65534, 65535)
    shallow = (deep >> 8).astype(np.uint8)
    ramp = np.tile(np.linspace(0, 65535, 128).round().astype(np.uint16), (128, 1))
    for name, image in (("deep", deep), ("shallow", shallow), ("ramp", ramp)):
        assert cv2.imwrite(str(tmp_path / f"{name}.png"), image)
    result = ok(
        facade(
            PAINT
            + """
stack, fill, at = masked()
node = ls.insert_generator_effect(at, STARTER["occlusion"])
try:
    missing = sheet("none")
except ValueError as error:
    missing = str(error.__cause__)
bind("AO", "deep.png")
result = {"missing": missing, "receipt": sheet("plain"), "name": node.get_name(),
          "default": node.get_source().get_parameters()}
bare = ls.insert_levels_effect(at)  # not set yet: it changes nothing
sheet("bare")
ls.delete_node(bare)
def with_(folder, **values):
    neutral = {"ao_invert": 0, "global_invert": 0, "ao_balance": 0.5, "ao_contrast": 0.0,
               "global_balance": 0.5, "global_contrast": 0.0, "ao_blur": 0.0, "global_blur": 0.0}
    node.get_source().set_parameters({**neutral, **values})
    sheet(folder)
with_("global", global_invert=1)
with_("ao", ao_invert=1)
with_("both", ao_invert=1, global_invert=1)
with_("line", global_invert=1, global_balance=0.6, global_contrast=0.5)
with_("soft", ao_blur=4)
bind("AO", "shallow.png")
with_("shallow", global_invert=1)
bind("AO", "ramp.png")
with_("ramp")
"""
        )
    )
    assert "AO mesh map" in result["missing"], result["missing"]
    assert result["name"] == "Ambient Occlusion"
    assert result["default"] == {
        "ao_balance": 0.5,
        "ao_blur": 0.0,
        "ao_contrast": 0.0,
        "ao_invert": 0,
        "global_balance": 0.5,
        "global_blur": 0.0,
        "global_contrast": 0.0,
        "global_invert": 0,
    }
    assert uses(result["receipt"]) >= {"UzPainter's own generator 'ambient-occlusion'"}
    wide = deep.astype(np.int64)
    for folder, expected in (
        ("plain", wide),
        ("bare", wide),
        ("both", wide),
        ("global", 65535 - wide),
        ("ao", 65535 - wide),
        ("shallow", 65535 - 257 * shallow.astype(np.int64)),
    ):
        np.testing.assert_array_equal(codes(tmp_path / folder), expected, folder)
    # v -> clamp((v + 2 b - 3/2) / (1 - c) + 1/2) on the inverted map.
    line = np.clip(((65535 - wide) / 65535 + 2 * 0.6 - 1.5) / 0.5 + 0.5, 0, 1) * 65535
    assert np.abs(codes(tmp_path / "line") - line).max() <= 1
    assert np.abs(codes(tmp_path / "soft") - gaussian(wide, 4)).max() <= 1
    # Twice as fine, the ramp still rises by one even step a texel, away from its clamped ends.
    risen = codes(tmp_path / "ramp")
    assert (risen == risen[0]).all()
    steps = np.diff(risen[0][2:-2])
    assert steps.min() > 0 and abs(steps.mean() - 65535 / 254) < 3


def test_a_blur_keeps_a_constant_and_the_mean_and_wraps(facade: Run, tmp_path: Path) -> None:
    """Against the stated Gaussian, on a sheet of four tiles: texels cross the tiles' borders and
    the sheet's."""
    image = np.zeros((2048, 2048), np.uint16)
    image[:40, :60] = 65535  # a corner: the blur carries it over both borders
    image[1000:1050, 900:1200] = 40000  # across the four tiles
    assert cv2.imwrite(str(tmp_path / "blocks.png"), image)
    assert cv2.imwrite(str(tmp_path / "flat.png"), np.full((2048, 2048), 24248, np.uint16))
    result = ok(
        facade(
            PAINT
            + """
stack, fill, at = masked(2048)
flat = picture(at, "flat.png")
node = blur(at, 3)
sheet("flat", 11)
ls.delete_node(flat)
sheet("black", 11)
picture(ls.InsertPosition.below_node(node), "blocks.png")
node.get_source().set_parameters({"intensity": 1.5})
result = {"receipt": sheet("blocks", 11), "read": node.get_source().get_parameters()}
node.get_source().set_parameters({"intensity": 0.0})
sheet("none", 11)
"""
        )
    )
    assert result["read"] == {"intensity": 1.5}
    assert (codes(tmp_path / "flat") == 24248).all()
    assert (codes(tmp_path / "black") == 0).all()
    blurred = codes(tmp_path / "blocks")
    assert np.abs(blurred - gaussian(image, 1.5)).max() <= 1
    assert abs(blurred.mean() - image.mean()) < 0.5
    assert blurred[-1, -1] > 5000 and blurred[-1, 0] > 5000 and blurred[0, -1] > 5000
    np.testing.assert_array_equal(codes(tmp_path / "none"), image)
    assert uses(result["receipt"]) >= {"UzPainter's own filter 'blur'"}


def test_a_blur_runs_where_the_script_puts_it_and_looks_the_same_at_two_sizes(
    facade: Run, tmp_path: Path
) -> None:
    """Grunge, levels, blur, levels, in that order; the same intensity at twice the resolution is
    the same picture."""
    for size, log2 in ((256, 8), (512, 9)):
        ok(
            facade(
                PAINT
                + f"""
stack, fill, at = masked({size})
grunge(at, "noise_clouds_1", 1)
cut(at, 0.45, 0.62)
sheet("cut-{size}", {log2})
soft = blur(at, 6.0)
sheet("soft-{size}", {log2})
cut(at, 0.2, 0.9)
sheet("last-{size}", {log2})
"""
            )
        )
    for size in (256, 512):
        first, soft, last = (codes(tmp_path / f"{step}-{size}") for step in ("cut", "soft", "last"))
        assert np.abs(soft - gaussian(first, 6)).max() <= 1
        assert np.abs(last - cut(soft, 0.2, 0.9)).max() <= 1
        assert np.abs(soft - first).mean() > 1000
    fine = codes(tmp_path / "soft-512").reshape(256, 2, 256, 2).mean((1, 3))
    assert np.abs(fine - codes(tmp_path / "soft-256")).max() < 0.01 * 65535


def test_a_script_s_calls_run_unchanged_and_their_values_survive_a_save(
    facade: Run, tmp_path: Path
) -> None:
    ao = np.full((256, 256), 65535, np.uint16)
    ao[:, 100:140] = 9000
    assert cv2.imwrite(str(tmp_path / "ao.png"), ao)
    result = ok(
        facade(
            PAINT
            + """
stack, fill, at = masked()
bind("AO", "ao.png")
found = [r for r in resource.search("u:generator n:Ambient Occlusion")
         if r.gui_name().lower() == "ambient occlusion"]
generator = ls.insert_generator_effect(at, found[0].identifier())
generator.get_source().set_parameters({"global_invert": 1, "global_blur": 1})
cut(at, 0.38, 0.82)
soft = ls.insert_filter_effect(at, resource.search("s:starterassets u:filter n:Blur=")[0])
source = soft.get_source()
result = {
    "types": [str(generator.get_type()), str(soft.get_type()), str(found[0].type())],
    "order": [n.get_name() for n in fill.mask_effects()],
    "bad": [raises(source.set_parameters, values) for values in (
        {"intensity": 17.0}, {"intensity": "1"}, {"intensity": True}, {"blur": 1.0})],
    "switch": raises(generator.get_source().set_parameters, {"ao_invert": True}),
    "content": raises(ls.insert_filter_effect,
                      ls.InsertPosition.inside_node(fill, ls.NodeStack.Content), STARTER["blur"]),
    "swapped": raises(ls.insert_generator_effect, at, resource.search("Blur")[0]),
    "other": raises(ls.insert_filter_effect, at,
                    resource.ResourceID("starter_assets", "sharpen/sharpen")),
}
source.set_parameters({"intensity": 2.0})
exact = [p for p in uzpainter_native.project.evaluator_profiles() if p != "uzp-production-1"]
result["leave"] = raises(uzpainter_native.project.set_evaluator_profile, exact[0])
sheet("made")
project.save_as(WORK + "/paint.uzp", project.ProjectSaveMode.Full)
project.close()
project.open(WORK + "/paint.uzp")
fill = ls.get_root_layer_nodes(ts.get_active_stack())[0]
again = [n.get_source().get_parameters() for n in fill.mask_effects() if hasattr(n, "get_source")]
result["again"] = [[type(v).__name__ for v in p.values()] for p in again]
result["values"] = [again[0]["intensity"], again[1]["global_invert"], again[1]["global_blur"]]
result["receipt"] = sheet("reopened")
"""
        )
    )
    kinds = ["NodeType.GeneratorEffect", "NodeType.FilterEffect", "Type.SUBSTANCE"]
    assert result["types"] == kinds
    assert [result["order"][0], result["order"][-1]] == ["Blur", "Ambient Occlusion"]
    assert result["bad"][0] == "ValueError: intensity is in [0, 16]"
    assert all(problem.startswith("TypeError") for problem in result["bad"][1:3]), result["bad"]
    assert result["bad"][3] == "ValueError: unknown procedural parameter: blur"
    assert result["switch"].startswith("TypeError"), result["switch"]
    assert result["content"].startswith("NotYetSupported"), result["content"]
    assert result["swapped"] == "ValueError: Blur is a filter, not a generator"
    assert result["other"].startswith("UnsupportedProcedural"), result["other"]
    assert result["leave"].startswith("NotYetSupported"), result["leave"]
    floats = ["float"] * 3
    assert result["again"] == [["float"], [*floats, "int", *floats, "int"]]
    assert result["values"] == [2.0, 1, 1.0]
    made = codes(tmp_path / "made")
    np.testing.assert_array_equal(made, codes(tmp_path / "reopened"))
    # Dark where the map is closed: the crevice is selected, with soft borders, the rest is not.
    assert made[:, 120].min() > 60000 and made[:, 200:].max() == 0
    assert 20000 < made[0, 100] < 45000
    assert uses(result["receipt"]) >= {
        "UzPainter's own generator 'ambient-occlusion'",
        "UzPainter's own filter 'blur'",
        "a generator effect (phase3.2_proc-generator-families)",
        "a filter effect (phase3.2_proc-filter-families)",
    }


def test_an_exact_project_keeps_refusing_them(facade: Run) -> None:
    result = ok(
        facade(
            PAINT
            + """
stack = create()
fill, at = white_over_black(stack)
revision = uzpainter_native.project.revision()
native = at._native()
result = {
    "refused": {
        **{name: raises(resource.search, name) for name in (
            "noise_clouds_1", "noise_clouds_2", "noise_clouds_3", "cracks_leather",
            "Ambient Occlusion", "Blur")},
        "generator": raises(ls.insert_generator_effect, at, STARTER["occlusion"]),
        "filter": raises(ls.insert_filter_effect, at, STARTER["blur"]),
        **{url: raises(uzpainter_native.layerstack.insert_production_effect, native,
            url) for url in (
            "uzasset://production-generator/ambient-occlusion@1",
            "uzasset://production-filter/blur@1")},
    },
    "unknown": raises(uzpainter_native.layerstack.insert_production_effect, native,
                      "uzasset://production-filter/sharpen@1"),
    "unchanged": uzpainter_native.project.revision() == revision and not fill.mask_effects(),
}
"""
        )
    )
    for what, problem in result["refused"].items():
        assert problem and problem.startswith(("NotYetSupported", "UnsupportedProcedural")), (
            what,
            problem,
        )
    assert result["unknown"].startswith("ValueError: no own effect")
    assert result["unchanged"]
