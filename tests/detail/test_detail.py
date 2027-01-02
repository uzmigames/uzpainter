"""`UzPainter.exe detail`, the shared tiles laid on a set (`src/detail/DETAIL.md`). No GPU.

The meshes are flat strips whose place, size and angle on the sheet are known, so the weights, the
angles and the repeats have one right answer. The material is computed node by node, as the engine
does it, and compared with the arithmetic of the format.
"""

from __future__ import annotations

import hashlib
import json
import math
import subprocess
from collections.abc import Callable
from pathlib import Path
from typing import Any

import numpy as np
import numpy.typing as npt
import pytest

from tests.mesh.mesh_fixtures import GltfNode, Primitive, gltf_document, write_glb
from tools.images import png

LIBRARY = Path(__file__).resolve().parents[2] / "assets" / "detail" / "library.json"
SIDE, QUARTER = 128, 32
TEXELS_PER_CM = 2.0  # so the sheet is 64 cm wide
COLOURS = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0), (0, 255, 255), (255, 0, 255)]
Image = npt.NDArray[np.int64]
Vector = npt.NDArray[np.float64]


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def flat(side: int, *value: int) -> Image:
    return np.full((side, side, len(value)), value, np.int64)


def columns(count: int) -> Image:
    """An ID map with a band for each of the first `count` colours, from left to right."""
    image = flat(SIDE, 0, 0, 0)
    for i in range(count):
        image[:, i * SIDE // count : (i + 1) * SIDE // count] = COLOURS[i]
    return image


class Case:
    """A plan and its files in `folder`. `plan` may be changed until `run`."""

    def __init__(self, exe: Path, folder: Path) -> None:
        self.exe, self.folder = exe, folder
        self.strip = Primitive([], [], [], [])
        self.plan: dict[str, Any] = {
            "schema": "uz/detail-plan/1",
            "name": "Set",
            "maps": {
                "Albedo": self.image("a.png", flat(SIDE, 120, 90, 60)),
                "Normal": self.image("n.png", flat(SIDE, 128, 128, 255)),
                "ORM": self.image("o.png", flat(SIDE, 250, 130, 7)),
            },
            "normal_green": "up",
            "regions": {},
            "engine": {"textures": "Beast/Textures", "tiles": "Shared/Detail"},
        }
        self.library("plain", "fibres")

    def file(self, name: str) -> dict[str, str]:
        return {"file": name, "sha256": digest(self.folder / name)}

    def image(self, name: str, image: Image) -> dict[str, str]:
        png.write(self.folder / name, image, 8)
        return self.file(name)

    def library(self, *names: str) -> None:
        """Tiles of 10 cm; `fibres` has a direction."""
        tiles = {}
        for i, name in enumerate(names):
            tiles[name] = {
                **self.image(f"T_{name}.png", flat(16, 127, 128, 127, 128 + i)),
                "size_mm": 100,
                "directional": name == "fibres",
                "strength": {"tone": 0.3, "relief": 0.5, "roughness": 0.1},
            }
        text = json.dumps({"schema": "uz/detail-library/1", "tiles": tiles})
        (self.folder / "library.json").write_text(text, encoding="utf-8")
        self.plan["library"] = self.file("library.json")

    def regions(self, id_map: Image, *regions: dict[str, Any]) -> None:
        self.plan["id_map"] = self.image("id.png", id_map)
        self.plan["regions"] = {
            f"R{i}": {"colour": list(COLOURS[i]), **region} for i, region in enumerate(regions)
        }

    def add(self, x: float, y: float, width: float, length: float, degrees: float = 0.0) -> None:
        """A strip in centimetres with its middle at texel (x, y).

        Its long way on the sheet is `degrees` from down to the right.
        """
        positions, normals, uvs = self.strip.positions, self.strip.normals, self.strip.uvs
        assert normals is not None and uvs is not None
        first, rows = len(positions), 16
        c, s = math.cos(math.radians(degrees)), math.sin(math.radians(degrees))
        for row in range(rows + 1):
            for across in (-width / 2, width / 2):
                along = length * (row / rows - 0.5)
                # The strips are apart in space, and lie some other way there than on the sheet.
                positions.append((first + along / 100, 0.0, across / 100))
                normals.append((0.0, 1.0, 0.0))
                u = x + TEXELS_PER_CM * (across * c + along * s)
                v = y + TEXELS_PER_CM * (along * c - across * s)
                uvs.append((u / SIDE, v / SIDE))
            if row < rows:
                a = first + 2 * row
                self.strip.indices += [a, a + 1, a + 3, a, a + 3, a + 2]

    def start(self) -> subprocess.CompletedProcess[str]:
        nodes = [GltfNode("Set", mesh=0)]
        write_glb(self.folder / "m.glb", *gltf_document([[self.strip]], nodes, ["Set"], [0]))
        self.plan.setdefault("mesh", self.file("m.glb"))
        (self.folder / "plan.json").write_text(json.dumps(self.plan), encoding="utf-8")
        plan, out = str(self.folder / "plan.json"), str(self.folder / "out")
        return subprocess.run(
            [str(self.exe), "detail", "--plan", plan, "--out", out],
            capture_output=True,
            text=True,
            encoding="utf-8",
            timeout=120,
            check=False,
        )

    def run(self) -> dict[str, Any]:
        """Checks the files against the report."""
        done = self.start()
        assert done.returncode == 0, done.stdout + done.stderr
        out = self.folder / "out"
        assert (out / "Set_detail-report.json").read_text(encoding="utf-8") == done.stdout
        report: dict[str, Any] = json.loads(done.stdout)
        for entry in report["files"]:
            assert digest(out / entry["file"]) == entry["sha256"]
        listed = {entry["file"] for entry in report["files"]} | {"Set_detail-report.json"}
        assert {each.name for each in out.iterdir()} == listed
        return report

    def refused(self) -> str:
        """The reason, given as one JSON line; nothing is written."""
        done = self.start()
        assert done.returncode == 1, done.stdout + done.stderr
        assert done.stdout == ""
        assert not (self.folder / "out").exists()
        return str(json.loads(done.stderr)["error"])

    def made(self, role: str) -> Image:
        return np.asarray(png.read(self.folder / "out" / f"Set_{role}.png"), np.int64)

    def written(self, name: str) -> dict[str, Any]:
        text = (self.folder / "out" / name).read_text(encoding="utf-8")
        read: dict[str, Any] = json.loads(text)
        return read


@pytest.fixture
def case(detail_exe: Path, tmp_path: Path) -> Case:
    return Case(detail_exe, tmp_path)


def two_halves(case: Case) -> None:
    """`plain` on the left; on the right `fibres` at 0.5, on a strip turned by 30 degrees."""
    case.regions(columns(2), {"tile": "plain"}, {"tile": "fibres", "amount": 0.5})
    case.add(32, 64, 20, 40)
    case.add(96, 64, 5, 25, 30)


# The weights


def test_each_tile_lies_on_its_region(case: Case) -> None:
    two_halves(case)
    report = case.run()
    weights = case.made("Detail")
    assert weights.shape == (QUARTER, QUARTER, 4)
    assert [t["name"] for t in report["tiles"]] == ["plain", "fibres"]  # the widest first
    assert (weights[:, : QUARTER // 2] == [255, 0, 0, 0]).all()
    assert (weights[:, QUARTER // 2 :] == [0, 128, 0, 0]).all()
    assert report["regions_cm2"] == pytest.approx({"R0": 800, "R1": 125}, rel=1e-3)
    assert report["sheet_mm"] == pytest.approx(640, rel=1e-4)
    assert [t["repeats"] for t in report["tiles"]] == pytest.approx([6.4, 6.4], rel=1e-4)


def test_the_weights_of_mixed_texels_are_never_more_than_the_whole(case: Case) -> None:
    case.library("a", "b", "c", "d")
    which = np.random.default_rng(3).integers(0, 4, (SIDE, SIDE))
    case.regions(np.array(COLOURS, np.int64)[which], *({"tile": name} for name in "abcd"))
    case.add(64, 64, 50, 50)
    case.run()
    total = case.made("Detail").sum(2)
    assert total.max() <= 255
    assert total.min() >= 253


def test_more_than_four_tiles_keep_the_widest_and_name_the_others(case: Case) -> None:
    names = "abcdef"
    case.library(*names)
    case.regions(columns(6), *({"tile": name} for name in names))
    for i, length in enumerate((10, 50, 20, 40, 5, 30)):
        case.add((i + 0.5) * SIDE / 6, 64, 4, length)
    report = case.run()
    assert [t["name"] for t in report["tiles"]] == ["b", "d", "f", "c"]
    assert [(t["name"], t["regions"]) for t in report["left_out"]] == [("a", ["R0"]), ("e", ["R4"])]
    weights = case.made("Detail")
    assert (weights[:, :5] == 0).all()  # the region of `a` shows the base alone


# The angle


@pytest.mark.parametrize(
    ("turned", "expected"), [(0, 0), (30, 30), (90, 90), (135, 135), (210, 30)]
)
def test_the_angle_is_that_of_the_island(case: Case, turned: float, expected: float) -> None:
    case.regions(columns(1), {"tile": "fibres"})
    case.add(64, 64, 5, 25, turned)
    report = case.run()
    apart = (report["turn"]["degrees"][0] - expected + 90) % 180 - 90
    assert abs(apart) < 2
    cosine, sine = case.made("DetailTurn")[16, 16, :2] / 255 * 2 - 1
    way = math.radians(expected)
    assert abs(cosine * math.sin(way) - sine * math.cos(way)) < 0.04
    assert sine > -0.01


def test_no_filter_mixes_two_islands(case: Case) -> None:
    case.regions(columns(1), {"tile": "fibres"})
    case.add(32, 64, 5, 25, 20)
    case.add(96, 64, 5, 25, 110)
    assert case.run()["turn"]["islands"] == 2
    turn = case.made("DetailTurn")
    assert len(np.unique(turn.reshape(-1, 3), axis=0)) == 2
    assert (turn[:, :13] == turn[16, 8]).all()
    assert (turn[:, 22:] == turn[16, 24]).all()


def test_without_a_tile_with_a_direction_there_is_no_angle(case: Case) -> None:
    case.regions(columns(1), {"tile": "plain"})
    case.add(64, 64, 20, 40)
    (case.folder / "out").mkdir()
    (case.folder / "out" / "Set_DetailTurn.png").write_bytes(b"of an earlier run")
    report = case.run()
    assert "turn" not in report
    assert not (case.folder / "out" / "Set_DetailTurn.png").exists()


# The light that goes through


@pytest.mark.parametrize("thin", ["black", "white"])
def test_the_alpha_of_the_orm_holds_the_light_only_when_asked(case: Case, thin: str) -> None:
    two_halves(case)
    case.run()
    assert not (case.folder / "out" / "Set_ORM.png").exists()
    assert case.written("Set_surface.json")["light_through"] is False
    case.plan["regions"]["R0"]["flesh"] = True
    case.plan["thickness"] = {**case.image("t.png", flat(SIDE, 55, 55, 55)), "thin": thin}
    case.run()
    orm = case.made("ORM")
    assert (orm[..., :3] == [250, 130, 7]).all()
    assert (orm[:, : SIDE // 2, 3] == (200 if thin == "black" else 55)).all()
    assert (orm[:, SIDE // 2 :, 3] == 0).all()
    assert case.written("Set_surface.json")["light_through"] is True


# The material: the pins of UzEngine's nodes (runtime/engine/material/material_expression.cpp)

PINS: dict[str, tuple[set[str], set[str]]] = {
    "PBROutput": (
        {"BaseColor", "Metallic", "Roughness", "Normal", "Emissive", "Opacity", "AO"},
        set(),
    ),
    "TextureSample": ({"UV"}, {"RGBA", "R", "G", "B", "A"}),
    "TexCoord": (set(), {"UV"}),
    "ComponentMask": ({"Input"}, {"Result"}),
    "Normalize": ({"Value"}, {"Result"}),
    "Sqrt": ({"Value"}, {"Result"}),
    **{
        name: ({"A", "B"}, {"Result"})
        for name in ("Add", "Subtract", "Multiply", "Divide", "Max", "Dot", "Append")
    },
}
WIDTH = {"float": 1, "float2": 2, "float3": 3, "float4": 4}
SRGB = {"Albedo", "BaseColor", "Diffuse", "Emissive", "Fuzz", "Scatter"}


def promoted(value: Vector, width: int) -> Vector:
    """`HlslMaterialTranslator::PromoteType`."""
    if len(value) == 1:
        return np.repeat(value, width)
    if len(value) >= width:
        return value[:width]
    return np.concatenate([value, np.zeros(width - len(value))])


def shade(
    graph: dict[str, Any], uv: Vector, sample: Callable[[str, Vector], Vector]
) -> dict[str, Vector]:
    """What the graph gives at `uv`, by the rules of the engine's translator."""
    nodes = {node["id"]: node for node in graph["expressions"]}
    known: dict[int, Vector] = {}

    def pin(node: dict[str, Any], name: str, width: int) -> Vector:
        wire = next(w for w in node["inputs"] if w["dstPin"] == name)
        if "srcExpr" not in wire:
            return np.array(wire["default"][:width], float)
        value = result(wire["srcExpr"])
        if wire["srcPin"] in ("R", "G", "B", "A"):
            value = value[["RGBA".index(wire["srcPin"])]]
        return promoted(value, width)

    def result(number: int) -> Vector:
        if number not in known:
            known[number] = computed(nodes[number])
        return known[number]

    def computed(node: dict[str, Any]) -> Vector:
        kind = node["type"]
        if kind == "TexCoord":
            return uv
        if kind == "TextureSample":
            at = pin(node, "UV", 2) if node.get("inputs") else uv
            return sample(node["stringParams"]["texturePath"], at)
        width = WIDTH[node["outputs"][0]["type"]]
        if kind == "ComponentMask":
            chosen = [i for i, c in enumerate("rgba") if node["intParams"][c]]
            assert len(chosen) == width
            return pin(node, "Input", 4)[chosen]
        if kind == "Append":
            parts = [pin(node, w["dstPin"], WIDTH[w["type"]]) for w in node["inputs"]]
            assert sum(len(p) for p in parts) == width
            return np.concatenate(parts)
        if kind == "Dot":
            return np.array([pin(node, "A", 3) @ pin(node, "B", 3)])
        if kind == "Normalize":
            value = pin(node, "Value", 3)
            return np.asarray(value / np.linalg.norm(value))
        if kind == "Sqrt":
            return np.asarray(np.sqrt(pin(node, "Value", width)))
        a, b = pin(node, "A", width), pin(node, "B", width)
        maths = {"Add": np.add, "Subtract": np.subtract, "Multiply": np.multiply}
        maths |= {"Divide": np.divide, "Max": np.maximum}
        return np.asarray(maths[kind](a, b), float)

    output = graph["expressions"][0]
    return {
        wire["dstPin"]: pin(output, wire["dstPin"], WIDTH[wire["type"]])
        for wire in output["inputs"]
    }


def slope(code: Vector) -> Vector:
    xy = code * 2 - 1
    return np.asarray(xy / math.sqrt(max(1 - float(xy @ xy), 0.04)))


@pytest.mark.parametrize("green", ["up", "down"])
def test_the_material_is_the_arithmetic_of_the_format(case: Case, green: str) -> None:
    two_halves(case)
    case.plan["normal_green"] = green
    case.plan["maps"]["Emissive"] = case.image("e.png", flat(SIDE // 2, 9, 9, 9))
    report = case.run()
    graph = case.written("Set.uzmat")
    nodes = graph["expressions"]
    assert (nodes[0]["id"], nodes[0]["type"], graph["version"]) == (1, "PBROutput", 1)
    assert graph["blendMode"] == "Opaque"
    kinds = {node["id"]: node["type"] for node in nodes}
    assert len(kinds) == len(nodes)
    for node in nodes:
        for wire in node.get("inputs", []):
            assert wire["dstPin"] in PINS[node["type"]][0]
            assert ("srcExpr" in wire) != ("default" in wire)
            if "srcExpr" in wire:
                assert wire["srcPin"] in PINS[kinds[wire["srcExpr"]]][1]
    samples = [node for node in nodes if node["type"] == "TextureSample"]
    textures = {node["name"]: node["stringParams"]["texturePath"] for node in samples}
    assert textures == {
        **{
            role: f"Beast/Textures/Set_{role}.uztexture"
            for role in ("Albedo", "Normal", "ORM", "Detail", "DetailTurn", "Emissive")
        },
        "Tile plain": "Shared/Detail/T_plain.uztexture",
        "Tile fibres": "Shared/Detail/T_fibres.uztexture",
    }
    assert len(samples) == report["textures"] <= 16
    assert set(textures) & SRGB == {"Albedo", "Emissive"}

    turn = math.radians(35)
    c, s = math.cos(turn), math.sin(turn)
    fixed = {
        "Albedo": [0.4, 0.3, 0.2, 1.0],
        "Normal": [0.6, 0.45, 0.98, 1.0],
        "ORM": [0.9, 0.5, 0.1, 1.0],
        "Detail": [0.6, 0.4, 0.0, 0.0],
        "DetailTurn": [c / 2 + 0.5, s / 2 + 0.5, 0.0, 1.0],
        "Emissive": [0.1, 0.2, 0.3, 1.0],
    }

    def tile(at: Vector) -> Vector:
        waves = np.sin(at[0] * np.array([1.0, 2.0, 3.0, 4.0]) + at[1])
        return np.asarray(0.5 + 0.2 * waves)

    def sample(path: str, at: Vector) -> Vector:
        role = path.split("_")[-1].removesuffix(".uztexture")
        return np.array(fixed[role]) if role in fixed else tile(at)

    uv = np.array([0.3, 0.7])
    made = shade(graph, uv, sample)
    up = np.array([1.0, 1.0 if green == "up" else -1.0])
    turned = np.array([[c, -s], [s, c]])
    plain = tile(uv * report["tiles"][0]["repeats"])
    fibres = tile(turned @ uv * report["tiles"][1]["repeats"])
    total = slope(np.array([0.6, 0.45])) * up
    total = total + slope(plain[[3, 1]]) * 0.6 * 0.5 + turned @ slope(fibres[[3, 1]]) * 0.4 * 0.5
    normal = np.array([*(total * up), 1.0])
    tone = (1 + (plain[0] * 2 - 1) * 0.6 * 0.3) * (1 + (fibres[0] * 2 - 1) * 0.4 * 0.3)
    rough = 0.5 + (plain[2] * 2 - 1) * 0.6 * 0.1 + (fibres[2] * 2 - 1) * 0.4 * 0.1
    assert made["Normal"] == pytest.approx(normal / np.linalg.norm(normal) / 2 + 0.5)
    assert made["BaseColor"] == pytest.approx(np.array([0.4, 0.3, 0.2]) * tone)
    assert made["Roughness"] == pytest.approx(rough)
    assert [*made["AO"], *made["Metallic"]] == [0.9, 0.1]
    assert made["Emissive"] == pytest.approx([0.1, 0.2, 0.3])


def test_an_albedo_with_holes_makes_the_material_masked(case: Case) -> None:
    two_halves(case)
    holes = flat(SIDE, 120, 90, 60, 255)
    holes[:9, :9, 3] = 0
    case.plan["maps"]["Albedo"] = case.image("a.png", holes)
    case.run()
    graph = case.written("Set.uzmat")
    assert graph["blendMode"] == "Masked"
    assert "Opacity" in {wire["dstPin"] for wire in graph["expressions"][0]["inputs"]}


def test_a_height_map_is_the_relief_of_the_material(case: Case) -> None:
    two_halves(case)
    case.run()
    plain = case.written("Set.uzmat")
    case.plan["maps"]["Height"] = case.image("h.png", flat(SIDE, 90, 90, 90))
    case.plan["height_cm"] = 1.5
    case.run()
    textures = case.plan["engine"]["textures"]
    relief = {"height": f"{textures}/Set_Height.uztexture", "depth": 1.5}
    assert case.written("Set.uzmat") == plain | {"relief": relief}
    surface = case.written("Set_surface.json")
    [entry] = [each for each in surface["maps"] if each["role"] == "Height"]
    assert surface["height_cm"] == 1.5 and entry["colour_space"] == "linear"


# What is refused


def unknown_name(case: Case) -> None:
    case.plan["regions"]["R0"]["tiles"] = "plain"


def unknown_tile(case: Case) -> None:
    case.plan["regions"]["R0"]["tile"] = "scales"


def changed_file(case: Case) -> None:
    case.plan["maps"]["ORM"]["sha256"] = "0" * 64


def region_left_out(case: Case) -> None:
    del case.plan["regions"]["R1"]


def flesh_without_thickness(case: Case) -> None:
    case.plan["regions"]["R0"]["flesh"] = True


def thickness_without_flesh(case: Case) -> None:
    case.plan["thickness"] = {**case.image("t.png", flat(SIDE, 9, 9, 9)), "thin": "black"}


def other_size(case: Case) -> None:
    case.plan["maps"]["Normal"] = case.image("n.png", flat(SIDE // 2, 128, 128, 255))


def no_tile(case: Case) -> None:
    for region in case.plan["regions"].values():
        region.pop("tile")
        region.pop("amount", None)


@pytest.mark.parametrize(
    ("spoil", "reason"),
    [
        (unknown_name, "regions.R0.tiles is not known"),
        (unknown_tile, "regions.R0.tile is 'scales', and the library has fibres, plain"),
        (changed_file, "o.png is not the file the plan was made for"),
        (region_left_out, "the colour #00ff00 on 14 % of the surface"),
        (flesh_without_thickness, "give the thickness map"),
        (thickness_without_flesh, 'write "flesh": true'),
        (other_size, "Albedo, Normal and ORM have one size"),
        (no_tile, "regions name no tile"),
    ],
)
def test_a_wrong_plan_is_refused(case: Case, spoil: Callable[[Case], None], reason: str) -> None:
    two_halves(case)
    spoil(case)
    assert reason in case.refused()


def test_a_file_of_the_plan_is_never_written_over(case: Case) -> None:
    two_halves(case)
    (case.folder / "out").mkdir()
    case.plan["id_map"] = case.image("out/Set_Detail.png", columns(2))
    before = digest(case.folder / "out" / "Set_Detail.png")
    done = case.start()
    assert done.returncode == 1
    assert "give another --out" in done.stderr
    assert digest(case.folder / "out" / "Set_Detail.png") == before
    assert len(list((case.folder / "out").iterdir())) == 1


# The library


def test_every_tile_of_the_library_changes_nothing_from_afar() -> None:
    library = json.loads(LIBRARY.read_text(encoding="utf-8"))
    assert library["schema"] == "uz/detail-library/1"
    assert set(library["tiles"]) == {"skin", "horn", "crust", "vessels", "muscle"}
    for tile in library["tiles"].values():
        path = LIBRARY.parent / tile["file"]
        assert digest(path) == tile["sha256"]
        image = np.asarray(png.read(path), float)
        assert image.shape == (512, 512, 4)
        assert image.mean((0, 1)) / 255 == pytest.approx(np.full(4, 0.5), abs=0.001)
