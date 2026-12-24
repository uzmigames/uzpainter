"""`tools/consumers/uzengine.py` (task phase6_uzengine-check): a set `cook-uzengine` made from PNG
maps passes, and each usual mistake is found and named. CPU only; UzEngine is not run."""

from __future__ import annotations

import json
import struct
from collections.abc import Callable
from pathlib import Path
from typing import Any

import cv2
import numpy as np
import pytest

from tests.export.test_uze_png_cook import cooked, normal_codes, write_png
from tools.consumers.uzengine import check, main

SIDE = 256


def smooth(seed: int, low: int, high: int, bands: int = 3) -> np.ndarray[Any, Any]:
    """Soft blots, as a painted map has: noise at 8 texels, enlarged."""
    small = np.random.default_rng(seed).uniform(low, high, (SIDE // 8, SIDE // 8, bands))
    large = cv2.resize(small, (SIDE, SIDE), interpolation=cv2.INTER_CUBIC)
    out: np.ndarray[Any, Any] = np.clip(np.round(large), 0, 255).astype(np.int64)
    return out.reshape(SIDE, SIDE, bands)


@pytest.fixture
def maps(tmp_path: Path) -> dict[str, Path]:
    folder = tmp_path / "maps"
    folder.mkdir()
    orm = np.concatenate([smooth(2, 180, 255, 1), smooth(3, 90, 200, 1), smooth(4, 0, 60, 1)], 2)
    normal = np.repeat(np.repeat(normal_codes(5, SIDE // 8), 8, 0), 8, 1)
    images = {"BaseColor": smooth(1, 20, 160), "Normal": normal, "ORM": orm}
    images["Emissive"] = smooth(6, 0, 40)
    return {name: write_png(folder / f"T_s_{name}.png", i, 8) for name, i in images.items()}


@pytest.fixture
def cook_set(export_tests: Path, tmp_path: Path, maps: dict[str, Path]) -> Callable[..., Path]:
    def make(convention: str = "opengl", **other: str) -> Path:
        slots = {"albedo": "BaseColor", "normal": "Normal", "orm": "ORM", "emissive": "Emissive"}
        chosen = {slot: maps[other.get(slot, name)] for slot, name in slots.items()}
        cooked(export_tests, tmp_path / "set", chosen, convention)
        return tmp_path / "set"

    return make


def rewire(folder: Path, change: Callable[[dict[int, Any]], None]) -> None:
    """Edits the nodes of the set's material, by id."""
    path = next(folder.glob("*.uzmat"))
    material = json.loads(path.read_text("utf-8"))
    change({node["id"]: node for node in material["expressions"]})
    path.write_text(json.dumps(material), encoding="utf-8")


def problems(folder: Path, maps: dict[str, Path], directx: bool = False) -> list[str]:
    report = check(folder, maps["ORM"].parent, directx)
    assert (report["status"] == "pass") == (report["problems"] == [])
    return list(report["problems"])


def test_a_cooked_set_passes(
    cook_set: Callable[..., Path], maps: dict[str, Path], capsys: pytest.CaptureFixture[str]
) -> None:
    arguments = ["--maps", str(maps["ORM"].parent), "--normal-convention", "opengl"]
    assert main([str(cook_set()), *arguments]) == 0
    report = json.loads(capsys.readouterr().out)
    assert {k: (v["texture"], v["channel"]) for k, v in report["inputs"].items()} == {
        "base colour": ("s_albedo.uztexture", "rgb"),
        "metallic": ("s_orm.uztexture", "b"),
        "roughness": ("s_orm.uztexture", "g"),
        "normal": ("s_normal.uztexture", "rgb"),
        "emissive": ("s_emissive.uztexture", "rgb"),
        "ambient occlusion": ("s_orm.uztexture", "r"),
    }


def test_a_normal_with_the_other_green_is_found(
    cook_set: Callable[..., Path], maps: dict[str, Path]
) -> None:
    assert problems(cook_set("directx"), maps) == ["normal: shows the normal with the other green"]


def test_swapped_maps_are_found(cook_set: Callable[..., Path], maps: dict[str, Path]) -> None:
    folder = cook_set(albedo="Emissive", emissive="BaseColor")
    assert problems(folder, maps) == [
        "base colour: shows the emissive",
        "emissive: shows the base colour",
    ]


def test_a_changed_channel_order_is_found(
    cook_set: Callable[..., Path], maps: dict[str, Path]
) -> None:
    folder = cook_set()

    def swap(nodes: dict[int, Any]) -> None:
        links = {link["pin"]: link for link in nodes[1]["inputs"]}
        links[1]["srcPin"], links[2]["srcPin"] = links[2]["srcPin"], links[1]["srcPin"]

    rewire(folder, swap)
    assert problems(folder, maps) == [
        "metallic: shows the roughness",
        "roughness: shows the metallic",
    ]


def test_a_wrong_colour_space_is_found(
    cook_set: Callable[..., Path], maps: dict[str, Path]
) -> None:
    folder = cook_set()
    texture = folder / "s_albedo.uztexture"
    data = bytearray(texture.read_bytes())
    data[24:28] = struct.pack("<I", 0)
    texture.write_bytes(data)
    rewire(folder, lambda nodes: nodes[3].update(name="Diffuse"))
    assert problems(folder, maps) == [
        "base colour: s_albedo.uztexture is marked linear",
        "normal: the engine reads a node named Diffuse as sRGB",
    ]


def test_a_missing_texture_or_input_never_passes(
    cook_set: Callable[..., Path], maps: dict[str, Path], capsys: pytest.CaptureFixture[str]
) -> None:
    folder = cook_set()
    rewire(folder, lambda nodes: nodes[1]["inputs"].pop())
    assert problems(folder, maps) == ["ambient occlusion: nothing is bound"]
    (folder / "s_orm.uztexture").unlink()
    arguments = ["--maps", str(maps["ORM"].parent), "--normal-convention", "opengl"]
    assert main([str(folder), *arguments]) == 1
    assert "s_orm.uztexture" in json.loads(capsys.readouterr().out)["problems"][0]
