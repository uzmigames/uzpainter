"""The library of alphas, `assets/alphas`, and `UzPainter.exe alphas`. CPU only."""

from __future__ import annotations

import hashlib
import json
import subprocess
from pathlib import Path
from typing import Any

import cv2
import numpy as np
import pytest

ALPHAS = Path(__file__).resolve().parents[2] / "assets" / "alphas"
NAMES = sorted(f.parent.relative_to(ALPHAS).as_posix() for f in ALPHAS.glob("*/*/alpha.json"))


def alphas(painter: Path, *arguments: object) -> subprocess.CompletedProcess[str]:
    command = [str(each) for each in (painter, "alphas", *arguments)]
    return subprocess.run(command, capture_output=True, encoding="utf-8", timeout=300, check=False)


def found(painter: Path, *arguments: object) -> list[dict[str, Any]]:
    ran = alphas(painter, *arguments)
    assert ran.returncode == 0, ran.stderr
    listed: list[dict[str, Any]] = json.loads(ran.stdout)["alphas"]
    return listed


def test_the_list_names_every_picture_by_its_hash() -> None:
    listed = json.loads((ALPHAS / "library.json").read_text(encoding="utf-8"))["alphas"]
    assert sorted(listed) == NAMES and len(NAMES) >= 199
    for name, sha256 in listed.items():
        assert hashlib.sha256((ALPHAS / name / "height.png").read_bytes()).hexdigest() == sha256
    assert len({name.split("/")[1] for name in NAMES}) == len(NAMES)
    record = json.loads((ALPHAS / "library.provenance.json").read_text(encoding="utf-8"))
    assert record["file"] == "library.json" and record["licence"] == "Apache-2.0"


@pytest.mark.parametrize("name", NAMES)
def test_an_alpha_says_what_it_is_and_goes_on_where_it_says_so(name: str) -> None:
    about = json.loads((ALPHAS / name / "alpha.json").read_text(encoding="utf-8"))
    kind, own = name.split("/")
    assert about["name"] == own and about["kind"].replace(" ", "_") == kind
    assert about["tiles"] in ("both", "along", "no") and about["use"]
    assert not any(word in about["use"] for word in ("--", "stamp.", "uzmesh"))
    read = cv2.imread(str(ALPHAS / name / "height.png"), cv2.IMREAD_UNCHANGED)
    assert read is not None and read.dtype == np.uint16
    picture = (read if read.ndim == 2 else read[..., 0]).astype(np.float64)
    shape = about["length_mm"] / about["width_mm"]
    assert picture.shape[0] / picture.shape[1] == pytest.approx(shape, rel=0.01)
    assert about["low_mm"] < about["high_mm"] and picture.max() > picture.min()
    for axis in {"both": (0, 1), "along": (0,), "no": ()}[about["tiles"]]:
        steps = np.abs(np.diff(picture, axis=axis)).mean(1 - axis)
        joint = np.abs(np.take(picture, 0, axis) - np.take(picture, -1, axis)).mean()
        assert joint < 1.3 * steps.max()


def test_the_command_finds_by_word_and_draws(painter: Path, tmp_path: Path) -> None:
    """The library beside the program is that of the repository."""
    every = found(painter)
    assert [f"{each['kind'].replace(' ', '_')}/{each['name']}" for each in every] == NAMES
    chains = {each["name"]: each for each in found(painter, "CHAIN")}
    assert {"Chain_Curb", "Chain_Mail", "Link_Chain"} <= set(chains) and len(chains) < 20
    about = json.loads((ALPHAS / "Bands" / "Chain_Curb" / "alpha.json").read_text(encoding="utf-8"))
    for key in ("use", "tiles", "width_mm", "length_mm", "low_mm", "high_mm"):
        assert chains["Chain_Curb"][key] == about[key]
    assert found(painter, "no such thing") == []

    sheet = tmp_path / "rivets.png"
    assert len(found(painter, "rivet", "--sheet", sheet)) >= 4
    drawn = cv2.imread(str(sheet), cv2.IMREAD_GRAYSCALE)
    assert drawn is not None and drawn.std() > 10


def test_the_light_comes_from_the_upper_left(painter: Path, tmp_path: Path) -> None:
    y, x = np.mgrid[0:256, 0:256] / 128 - 1 + 1 / 256
    dome = np.sqrt(np.clip(1 - (x**2 + y**2) / 0.64, 0, 1))
    folder = tmp_path / "own" / "Test" / "Dome"
    folder.mkdir(parents=True)
    cv2.imwrite(str(folder / "height.png"), np.rint(dome * 65535).astype(np.uint16))
    size = {"width_mm": 20, "length_mm": 20, "low_mm": 0, "high_mm": 4, "tiles": "no"}
    (folder / "alpha.json").write_text(json.dumps(size), encoding="utf-8")
    sheet = tmp_path / "dome.png"
    [told] = found(painter, "--library", tmp_path / "own", "--sheet", sheet)
    assert told["name"] == "Dome" and told["high_mm"] == 4
    drawn = cv2.imread(str(sheet), cv2.IMREAD_GRAYSCALE)
    assert drawn is not None
    lit = drawn[8:264, 8:264].astype(np.float64)
    upper_left, lower_right = lit[50:100, 50:100].mean(), lit[156:206, 156:206].mean()
    assert upper_left > lit[2:20, 2:20].mean() > lower_right + 40


@pytest.mark.parametrize(
    ("arguments", "code", "words"),
    [
        (("--library", "nowhere"), 1, "no library of alphas"),
        (("qqq", "--sheet", "x.png"), 1, "nothing to draw"),
        (("--paint", "x"), 2, "unknown option"),
        (("one", "two", "three"), 2, "one input file"),
    ],
)
def test_what_cannot_be_listed_is_said(
    painter: Path, arguments: tuple[str, ...], code: int, words: str
) -> None:
    ran = alphas(painter, *arguments)
    assert ran.returncode == code and words in ran.stderr
