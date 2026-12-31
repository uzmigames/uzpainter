"""Real work of Assets3D by the copy in use there and by the new release: the files must be equal.

    python -m pytest tools/consumers/same_results.py -s -p no:cacheprovider

Run it before a copy is renewed (`docs/release-folder.md` §4). Assets3D is only read. Its reports
name their folders and times, so they differ; every other file that differs is a failure.
"""

from __future__ import annotations

import hashlib
import json
import subprocess
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

ASSETS = Path("G:/UzmiGames/Assets3D")
PROGRAMS = {
    "old": ASSETS / "Tools/uzpainter/zig-out/bin/UzPainter.exe",
    "new": Path(__file__).resolve().parents[2] / "zig-out/release/bin/UzPainter.exe",
}


def run(which: str, *words: object) -> None:
    start = time.monotonic()
    command = [str(PROGRAMS[which]), *map(str, words)]
    done = subprocess.run(command, capture_output=True, text=True, encoding="utf-8")
    assert done.returncode == 0, (which, words[0], done.stdout[-800:], done.stderr[-800:])
    print(which, words[0], round(time.monotonic() - start, 1), "s", flush=True)


def same(folder: Path) -> None:
    def files(which: str) -> dict[str, str]:
        root = folder / which
        found = sorted(p for p in root.rglob("*") if p.is_file())
        return {
            p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in found
        }

    old, new = files("old"), files("new")
    other = [name for name in old if old[name] != new.get(name)]
    print(
        "equal:",
        len(old) - len(other),
        "different:",
        other,
        "only new:",
        sorted(set(new) - set(old)),
    )
    assert len(old) > len(other)
    assert all(name.endswith((".json", ".uzp")) for name in other), other


def test_unwrap(tmp_path: Path) -> None:
    pig = ASSETS / "Creatures/Animals/Farm Pig/Temp/Farm Pig/Temp/low/uv/in"
    words = (
        "--threads",
        8,
        "uv",
        "unwrap",
        pig / "low.glb",
        "--parts",
        pig / "parts.json",
        "--out",
    )
    with ThreadPoolExecutor(2) as pool:
        list(pool.map(lambda which: run(which, *words, tmp_path / which), PROGRAMS))
    same(tmp_path)


def test_bake(tmp_path: Path) -> None:
    llama = ASSETS / "Creatures/Mounts/Llama"
    asked = json.loads((llama / "Docs/analysis/bake/BAKE-head.json").read_text(encoding="utf-8"))
    regions, packed = ASSETS / asked["regions"], np.load(ASSETS / asked["packed"])
    layers = json.loads((regions / "legend.json").read_text(encoding="utf-8"))["layers"]
    parts = {
        "schema": "uzpainter/uv-parts/1",
        "parts": [
            {"name": str(name), "material": layers[int(m)]["material"]}
            for name, m in zip(packed["names"], packed["mat"], strict=True)
        ],
        "face_part": packed["part"].tolist(),
    }
    (tmp_path / "parts.json").write_text(json.dumps(parts), encoding="utf-8")
    head = llama / "Temp/bake/head"
    plan = {
        "schema": "uzpainter/bake/1",
        "name": "L",
        "mesh": str(head / "export/Llama_Low.fbx"),
        "texture_set": "Head",
        "high": str(head / "work/high-regions.fbx"),
        "legend": str(regions / "legend.json"),
        "parts": "parts.json",
        "size": 2048,
        "rays_cm": [round(100 * d, 6) for d in asked["rays_m"]],
        "ao": {"distance_cm": asked["ao_cm"], "rays": 64},
        "curvature": {"radius_cm": asked["curvature_radius_cm"], "rays": 16},
        "thickness": {"distance_cm": asked["thickness_cm"], "rays": 16, "spread": 30},
        "kin": asked["kin"],
        "own_first": True,
    }
    (tmp_path / "plan.json").write_text(json.dumps(plan), encoding="utf-8")
    for which in PROGRAMS:
        run(which, "bake", tmp_path / "plan.json", "--out", tmp_path / which)
    same(tmp_path)


def test_maps_and_review(tmp_path: Path) -> None:
    tack = ASSETS / "Creatures/Mounts/Destrier/Temp/painter-preview/tack-BridleNoble"
    project = tack / "Destrier tack-BridleNoble.uzp"
    for which in PROGRAMS:
        maps = tmp_path / which / "maps"
        run(which, "maps", project, "--out", maps, "--size", 1024)
        run(which, "review", project, "--out", tmp_path / which / "review", "--maps", maps)
    same(tmp_path)
