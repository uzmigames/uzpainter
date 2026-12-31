"""`tools/consumers/uzengine_show.py` (task phase6_uzengine-check): the project it writes for
UzEngine, its errors when the engine is missing or gives no picture, and one real picture."""

from __future__ import annotations

import json
from pathlib import Path
from typing import Any

import cv2
import pytest

import tools.consumers.uzengine_show as uzengine_show
from tests.mesh.mesh_fixtures import GltfNode, Primitive, gltf_document, write_glb
from tests.preview.conftest import NO_GPU
from tools.consumers.uzengine_show import Camera, NoPicture, Piece, look_camera, project, show

SPHERE = (
    Path(__file__).resolve().parents[1] / "fixtures" / "meshes" / "preview-sphere.obj"
)  # Radius 10 m.
CAMERA = Camera((8000.0, 0.0, 0.0), (0.0, 0.0, 0.0))


def sphere(path: Path) -> Path:
    """The sphere as a GLB: an OBJ comes out of `uzmesh.exe` black."""
    rows: dict[str, list[tuple[float, ...]]] = {"v": [], "vt": [], "vn": []}
    indices: list[int] = []
    for line in SPHERE.read_text(encoding="utf-8").splitlines():
        key, *words = line.split() or [""]
        if key in rows:
            rows[key].append(tuple(float(word) for word in words))
        elif key == "f":  # Point, uv and normal of a corner have one number.
            indices += [int(word.split("/")[0]) - 1 for word in words]
    ball: Any = {
        "positions": rows["v"],
        "normals": rows["vn"],
        "uvs": [(u, 1 - v) for u, v in rows["vt"]],
    }
    mesh = [[Primitive(indices=indices, material=0, **ball)]]
    return write_glb(path, *gltf_document(mesh, [GltfNode("ball", 0)], ["Green"], [0]))


def material(folder: Path, name: str, texture: bytes | None = None, **settings: Any) -> Path:
    """A `.uzmat` of one green colour, with a texture beside it when one is given."""
    colour = {"r": 0.02, "g": 0.6, "b": 0.02}
    nodes: list[dict[str, Any]] = [
        {"id": 1, "type": "PBROutput", "inputs": [{"pin": 0, "srcExpr": 2, "srcPin": 0}]},
        {"id": 2, "type": "ColorConstant", "name": "Green", "scalarParams": colour},
    ]
    folder.mkdir(exist_ok=True)
    if texture is not None:
        (folder / "a.uztexture").write_bytes(texture)
        path = {"texturePath": "a.uztexture"}
        nodes.append({"id": 3, "type": "TextureSample", "name": "Albedo", "stringParams": path})
    graph = {"version": 1, "name": name, "domain": "Surface", "expressions": nodes, **settings}
    file = folder / f"{name}.uzmat"
    file.write_text(json.dumps(graph), encoding="utf-8")
    return file


def fake_engine(folder: Path) -> Path:
    """The two programs by name only: a mesh that is a `.uzmesh` already needs neither to run."""
    folder.mkdir()
    for name in ("uzmesh.exe", "uzengine.exe"):
        (folder / name).touch()
    return folder


def finished(folder: Path) -> Path:
    mesh = folder / "body.uzmesh"
    mesh.write_bytes(b"mesh")
    return mesh


def test_the_project_holds_the_pieces_their_textures_and_the_camera(tmp_path: Path) -> None:
    eye: dict[str, Any] = {"shadingModel": "Eye", "shading": {"eyeSpan": 4.7}}
    mats = (material(tmp_path / "a", "Skin", b"skin"), material(tmp_path / "a", "Eye", **eye))
    out = tmp_path / "out"
    path = project([Piece(finished(tmp_path), mats)], CAMERA, out, fake_engine(tmp_path / "e"))

    settings = json.loads(path.read_text(encoding="utf-8"))
    content = path.parent / settings["content_root"]
    scene = json.loads((content / settings["default_scene"]).read_text(encoding="utf-8"))
    parts = {entity["name"]: entity["components"] for entity in scene["entities"]}
    assert parts["Piece0"]["mesh"] == {"asset": "body.uzmesh"}
    assert parts["Piece0"]["materials"] == [
        {"material_graph": "Skin.uzmat"},
        {"material_graph": "Eye.uzmat", **eye},
    ]
    assert (content / "body.uzmesh").read_bytes() == b"mesh"
    assert (content / "a.uztexture").read_bytes() == b"skin"
    assert parts["Camera"]["camera"]["active"] and parts["Camera"]["camera"]["fov"] == CAMERA.fov
    assert {"Sun", "Sky", "SkyLight"} <= parts.keys()


def test_two_different_textures_of_one_name_are_refused(tmp_path: Path) -> None:
    mats = (material(tmp_path / "a", "A", b"one"), material(tmp_path / "b", "B", b"two"))
    piece = Piece(finished(tmp_path), mats)
    with pytest.raises(NoPicture, match=r"two different files are named a\.uztexture"):
        project([piece], CAMERA, tmp_path / "out", fake_engine(tmp_path / "e"))


def test_a_missing_engine_is_an_error_and_not_a_pass(tmp_path: Path) -> None:
    piece = Piece(finished(tmp_path), (material(tmp_path / "a", "A"),))
    with pytest.raises(NoPicture, match=r"UzEngine is not here: .*uzengine\.exe is missing"):
        show([piece], CAMERA, tmp_path / "out", engine=tmp_path / "nowhere")
    assert not (tmp_path / "out").exists()


def test_a_run_without_a_picture_is_an_error(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    monkeypatch.setattr(uzengine_show, "_run", lambda command, cwd, timeout: "")
    piece = Piece(finished(tmp_path), (material(tmp_path / "a", "A"),))
    with pytest.raises(NoPicture, match="without a picture"):
        show([piece], CAMERA, tmp_path / "out", engine=fake_engine(tmp_path / "e"))


def test_the_camera_of_a_look_view_stands_in_front_and_on_the_models_left() -> None:
    front = look_camera(0, 0, (0.1, -0.2, 1.5), 2.0)
    assert front.look == pytest.approx((20, -10, 150))
    assert front.position[0] > 1000 and front.position[1:] == pytest.approx((-10, 150))
    assert look_camera(90, 0, (0, 0, 0), 2.0).position[1] < -1000


@pytest.mark.skipif(NO_GPU, reason="UZP_NO_GPU=1: UzEngine needs a DX12 hardware adapter")
def test_the_engine_draws_a_green_ball_in_the_middle(tmp_path: Path) -> None:
    piece = Piece(sphere(tmp_path / "ball.glb"), (material(tmp_path / "a", "Green"),))
    # The meter of the engine makes a dark green on a bright sky almost white.
    dark = ("--cvar", "r.AutoExposure.Bias=-2")
    file = show([piece], CAMERA, tmp_path / "out", (256, 256), options=dark)
    picture = cv2.imread(str(file))
    assert picture is not None and picture.shape == (256, 256, 3)
    blue, green, red = picture[118:138, 118:138].reshape(-1, 3).mean(0)
    assert green > 1.5 * max(blue, red)
    corner = picture[:20, :20].reshape(-1, 3).mean(0)
    assert corner[1] < 1.2 * max(corner[0], corner[2])
