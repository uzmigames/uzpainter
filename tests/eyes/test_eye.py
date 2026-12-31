"""`UzPainter.exe eye`, the maps of an eye from a file of settings. No GPU is involved.

The look is not held by hashes: the tests hold what is read and refused, which files are written,
that the bytes are the same every time, and that the middle of the pupil is dark.
"""

from __future__ import annotations

import hashlib
import json
import os
import subprocess
from pathlib import Path
from typing import Any

import numpy as np
import numpy.typing as npt
import pytest

from tools.images import png

PRESETS = Path(__file__).resolve().parents[2] / "assets" / "eyes"
EXAMPLES = ["glutton", "llama", "goatfiend"]
SMALL = ("--size", "256")
MAPS = ["BaseColor", "Normal", "ORM"]


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def settings(**more: Any) -> dict[str, Any]:
    return {"schema": "uz/eye/1", "name": "Eye", **more}


class Case:
    def __init__(self, exe: Path, folder: Path) -> None:
        self.exe = exe
        self.folder = folder

    def write(self, given: object, name: str = "settings.json") -> Path:
        path = self.folder / name
        path.write_text(given if isinstance(given, str) else json.dumps(given), encoding="utf-8")
        return path

    def start(
        self, *arguments: str, threads: int | None = None
    ) -> subprocess.CompletedProcess[str]:
        environment = dict(os.environ)
        if threads is not None:
            environment["UZP_THREADS"] = str(threads)
        return subprocess.run(
            [str(self.exe), "eye", *arguments],
            capture_output=True,
            text=True,
            encoding="utf-8",
            env=environment,
            timeout=120,
            check=False,
        )

    def run(
        self, path: Path, *more: str, out: str = "out", threads: int | None = None
    ) -> dict[str, Any]:
        """Paints into an empty folder and checks the files against the report."""
        folder = self.folder / out
        done = self.start(str(path), "--out", str(folder), *more, threads=threads)
        assert done.returncode == 0, done.stdout + done.stderr
        report: dict[str, Any] = json.loads(done.stdout)
        written = folder / f"{report['name']}_eye-report.json"
        assert written.read_text(encoding="utf-8") == done.stdout
        for entry in report["maps"]:
            assert entry["file"] == f"{report['name']}_{entry['role']}.png"
            assert digest(folder / entry["file"]) == entry["sha256"]
        listed = {entry["file"] for entry in report["maps"]}
        assert {each.name for each in folder.iterdir()} == listed | {written.name}
        return report

    def refused(self, path: Path, *more: str) -> str:
        """The reason, given as one JSON line; nothing is written."""
        out = self.folder / "out"
        done = self.start(str(path), "--out", str(out), *more)
        assert done.returncode == 1, done.stdout + done.stderr
        assert done.stdout == ""
        assert not out.exists()
        error = json.loads(done.stderr)
        assert list(error) == ["error"]
        return str(error["error"])

    def image(self, name: str, role: str, out: str = "out") -> npt.NDArray[np.int64]:
        return np.asarray(png.read(self.folder / out / f"{name}_{role}.png"), np.int64)


@pytest.fixture
def case(eyes_exe: Path, tmp_path: Path) -> Case:
    return Case(eyes_exe, tmp_path)


def middle(image: npt.NDArray[np.int64]) -> npt.NDArray[np.int64]:
    half = image.shape[0] // 2
    return image[half - 2 : half + 2, half - 2 : half + 2]


@pytest.mark.parametrize("example", EXAMPLES)
def test_an_example_passes_and_its_pupil_is_dark(case: Case, example: str) -> None:
    path = PRESETS / f"{example}.json"
    given = json.loads(path.read_text(encoding="utf-8"))
    report = case.run(path, *SMALL)
    name = given["name"]
    assert report["name"] == name
    assert [entry["role"] for entry in report["maps"]] == MAPS + (
        ["Emissive"] if given.get("glow", 0) > 0 else []
    )
    for entry in report["maps"]:
        assert case.image(name, entry["role"]).shape == (256, 256, 3)
    hole = np.asarray(report["settings"]["hole"])
    assert hole.max() < 32
    assert np.abs(middle(case.image(name, "BaseColor")) - hole).max() <= 6
    assert (middle(case.image(name, "ORM"))[..., 2] == 0).all()  # no height in the hole
    if given.get("glow", 0) > 0:
        glow = case.image(name, "Emissive")
        assert middle(glow).max() <= 2
        assert glow.max() > 32


@pytest.mark.parametrize("example", EXAMPLES)
def test_an_example_has_its_provenance_record(example: str) -> None:
    path = PRESETS / f"{example}.provenance.json"
    record = json.loads(path.read_text(encoding="utf-8"))
    assert record["asset"] == example
    assert record["file"] == f"{example}.json"


def test_the_report(case: Case) -> None:
    path = case.write(settings(iris=0.5, share=0.6, seed=7, mid=[10, 20, 30]))
    report = case.run(path, *SMALL)
    assert report["schema"] == "uz/eye-report/1"
    assert report["name"] == "Eye"
    assert report["settings_sha256"] == digest(path)
    assert report["size"] == 256
    assert report["iris_texels"] == 153  # 0.6 of 256
    assert report["normal_green"] == "up"
    assert report["orm"] == {"r": "occlusion", "g": "roughness", "b": "height"}
    assert report["full_height"] == pytest.approx(0.015)
    used = report["settings"]
    assert (used["iris"], used["share"], used["seed"]) == (0.5, 0.6, 7)
    assert used["mid"] == [10, 20, 30]
    assert used["pupil"] == "round"
    assert used["glow"] == 0


@pytest.mark.parametrize("glow", [None, 0, 0.5])
def test_emissive_only_with_glow(case: Case, glow: float | None) -> None:
    given = settings() if glow is None else settings(glow=glow)
    report = case.run(case.write(given), *SMALL)
    roles = [entry["role"] for entry in report["maps"]]
    assert roles == ([*MAPS, "Emissive"] if glow else MAPS)


@pytest.mark.parametrize("example", ["glutton", "goatfiend"])
def test_the_bytes_do_not_depend_on_the_run_or_the_threads(case: Case, example: str) -> None:
    path = PRESETS / f"{example}.json"
    first = case.run(path, *SMALL, out="one", threads=1)
    assert case.run(path, *SMALL, out="eight", threads=8) == first
    assert case.run(path, *SMALL, out="again", threads=8) == first


def test_another_seed_is_another_eye(case: Case) -> None:
    one = case.run(case.write(settings(seed=1)), *SMALL, out="one")
    two = case.run(case.write(settings(seed=2)), *SMALL, out="two")
    assert one["maps"][0]["sha256"] != two["maps"][0]["sha256"]


@pytest.mark.parametrize(("more", "size"), [((), 1024), (("--size", "512"), 512)])
def test_the_size_of_the_maps(case: Case, more: tuple[str, ...], size: int) -> None:
    report = case.run(case.write(settings()), *more)
    assert report["size"] == size
    for role in MAPS:
        assert case.image("Eye", role).shape == (size, size, 3)


@pytest.mark.parametrize("size", ["0", "300", "4096"])
def test_a_size_that_is_not_offered_is_refused(case: Case, size: str) -> None:
    assert "--size" in case.refused(case.write(settings()), "--size", size)


@pytest.mark.parametrize(
    ("given", "named"),
    [
        (settings(sparkle=1), "sparkle is not known"),
        (settings(share="big"), "share"),
        (settings(seed=1.5), "seed"),
        (settings(mid=[1, 2]), "mid"),
        (settings(mid=[1, 2, 3.5]), "mid"),
        (settings(pupil=3), "pupil"),
        (settings(name=5), "name"),
        (settings(share=0.9), "share"),
        (settings(iris=0.1), "iris"),
        (settings(seed=-1), "seed"),
        (settings(veins=201), "veins"),
        (settings(mid=[0, 0, 256]), "mid"),
        (settings(pupil="star"), "pupil"),
        ({"name": "Eye"}, "schema is missing"),
        (settings(schema="uz/eye/2"), "schema"),
        ({"schema": "uz/eye/1"}, "name is missing"),
        (settings(name=""), "name"),
        (settings(name="two words"), "name"),
        (settings(name="../Eye"), "name"),
        ([settings()], "object"),
    ],
)
def test_wrong_settings_are_refused(case: Case, given: object, named: str) -> None:
    assert named in case.refused(case.write(given), *SMALL)


def test_a_file_that_is_not_json_or_is_not_there_is_refused(case: Case) -> None:
    case.refused(case.write("{"), *SMALL)
    assert "cannot read" in case.refused(case.folder / "none.json", *SMALL)


def test_the_settings_are_not_written_over(case: Case) -> None:
    path = case.write(settings(), name="Eye_eye-report.json")
    before = path.read_bytes()
    done = case.start(str(path), "--out", str(case.folder), *SMALL)
    assert done.returncode == 1, done.stdout + done.stderr
    assert path.read_bytes() == before
    assert list(case.folder.iterdir()) == [path]


@pytest.mark.parametrize(
    "more",
    [(), ("--out",), ("--out", "out", "--size", "big"), ("--out", "out", "--colour", "1")],
)
def test_a_wrong_command_line_shows_the_usage(case: Case, more: tuple[str, ...]) -> None:
    done = case.start(str(case.write(settings())), *more)
    assert done.returncode == 2, done.stdout + done.stderr
    assert "usage: UzPainter.exe eye" in done.stderr


def test_an_old_glow_map_does_not_stay(case: Case) -> None:
    case.run(case.write(settings(glow=0.5)), *SMALL)
    assert (case.folder / "out" / "Eye_Emissive.png").is_file()
    report = case.run(case.write(settings()), *SMALL)  # `run` allows only the listed files
    assert [entry["role"] for entry in report["maps"]] == MAPS
