"""`python -m tools.renew_copy` (`docs/release-folder.md` §4) on small made folders.

The stand-in for the program is a text file that holds what `--version` would say; the running
program is a small system executable copied into the copy."""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import zipfile
from hashlib import sha256
from pathlib import Path
from typing import Any

import pytest

from tools import renew_copy
from tools.program import EXE

PROGRAM = f"UzPainter{EXE}"
EXE_IN_COPY = f"zig-out/bin/{PROGRAM}"


def program(build: str, dirty: bool = False, mode: str = "ReleaseFast") -> str:
    return json.dumps({"commit": build, "uncommitted_changes": dirty, "build_mode": mode})


def stand_in(path: Path) -> dict[str, Any]:
    said: dict[str, Any] = json.loads(path.read_text(encoding="utf-8"))
    return said


def make(folder: Path, files: dict[str, str]) -> Path:
    for name, text in files.items():
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
    return folder


def content(folder: Path) -> dict[str, str]:
    return {
        p.relative_to(folder).as_posix(): p.read_text(encoding="utf-8", errors="replace")
        for p in folder.rglob("*")
        if p.is_file() and p.suffix not in (".zip", ".json")
    }


OLD = {
    EXE_IN_COPY: program("old"),
    "zig-out/bin/lib.dll": "old lib",
    "zig-out/bin/same.dll": "same",
    "adapters/a.py": "old adapter",
}
OTHER = {"notes.txt": "mine", "zig-out/bin/extra.dll": "not in any release"}
NEW = {
    f"bin/{PROGRAM}": program("new"),
    "bin/lib.dll": "new lib",
    "bin/same.dll": "same",
    "bin/more.dll": "more",
    "adapters/a.py": "new adapter",
}
RENEWED = {
    EXE_IN_COPY: program("new"),
    "zig-out/bin/lib.dll": "new lib",
    "zig-out/bin/same.dll": "same",
    "zig-out/bin/more.dll": "more",
    "adapters/a.py": "new adapter",
}
ZIP = f"UzPainter-{sha256(program('old').encode()).hexdigest()[:8]}.zip"


@pytest.fixture
def copy(tmp_path: Path) -> Path:
    return make(tmp_path / "copy", OLD | OTHER)


@pytest.fixture
def release(tmp_path: Path) -> Path:
    return make(tmp_path / "release", NEW)


def run(copy: Path, release: Path, *options: str) -> int:
    return renew_copy.main([str(copy), "--release", str(release), *options], version=stand_in)


def test_shows_first_and_does_nothing(
    copy: Path, release: Path, capsys: pytest.CaptureFixture[str]
) -> None:
    before = content(copy)
    assert run(copy, release) == 0
    said = capsys.readouterr().out
    assert "change: 3" in said and "new: 1" in said and "zig-out/bin/more.dll" in said
    assert "left alone: 2" in said and "notes.txt" in said and ZIP in said
    assert content(copy) == before and not list(copy.glob("*.zip"))
    assert run(copy, release, "--back") == 1  # nothing was kept


def test_renews_keeps_the_former_version_and_goes_back(copy: Path, release: Path) -> None:
    assert run(copy, release, "--yes") == 0
    assert content(copy) == RENEWED | OTHER
    with zipfile.ZipFile(copy / ZIP) as archive:
        assert {n: archive.read(n).decode() for n in archive.namelist()} == OLD
    assert run(copy, release, "--back") == 0
    assert content(copy) == RENEWED | OTHER
    assert run(copy, release, "--back", "--yes") == 0
    assert content(copy) == OLD | OTHER


def test_a_file_no_longer_in_the_release(
    copy: Path, release: Path, capsys: pytest.CaptureFixture[str]
) -> None:
    assert run(copy, release, "--yes") == 0
    (release / "bin" / "lib.dll").unlink()
    make(release, {f"bin/{PROGRAM}": program("third")})
    capsys.readouterr()
    assert run(copy, release) == 0
    assert "removed: 1\n  zig-out/bin/lib.dll" in capsys.readouterr().out
    assert run(copy, release, "--yes") == 0
    assert not (copy / "zig-out/bin/lib.dll").exists()
    assert (copy / "zig-out/bin/extra.dll").is_file()
    assert run(copy, release, "--back", "--yes") == 0
    assert content(copy) == RENEWED | OTHER


def test_only_the_newest_kept_version_stays(
    copy: Path, release: Path, capsys: pytest.CaptureFixture[str]
) -> None:
    make(copy, {"UzPainter-00000000.zip": "an older one"})
    assert run(copy, release) == 0
    assert "deleted: UzPainter-00000000.zip" in capsys.readouterr().out
    assert (copy / "UzPainter-00000000.zip").is_file()
    assert run(copy, release, "--yes") == 0
    assert [p.name for p in copy.glob("*.zip")] == [ZIP]


@pytest.mark.parametrize(
    ("built", "why"),
    [
        (program("new", dirty=True), "uncommitted"),
        (program("new", mode="Debug"), "not optimized"),
    ],
)
def test_refuses_the_release(
    copy: Path, release: Path, built: str, why: str, capsys: pytest.CaptureFixture[str]
) -> None:
    make(release, {f"bin/{PROGRAM}": built})
    assert run(copy, release, "--yes") == 1
    assert why in capsys.readouterr().err
    assert content(copy) == OLD | OTHER


def test_an_executable_that_does_not_say_its_version() -> None:
    with pytest.raises(renew_copy.Refused):
        renew_copy.read_version(Path(sys.executable))


@pytest.mark.parametrize("options", [("--yes",), ("--back", "--yes")])
def test_refuses_while_a_program_runs_from_the_copy(
    copy: Path, release: Path, options: tuple[str, ...], capsys: pytest.CaptureFixture[str]
) -> None:
    if os.name == "nt":
        source = Path(os.environ["SYSTEMROOT"]) / "System32" / "PING.EXE"
        arguments = ["-n", "60", "127.0.0.1"]
    else:
        source, arguments = Path("/bin/sleep"), ["60"]
    running = copy / "zig-out" / "bin" / f"waiting{EXE}"
    shutil.copy2(source, running)
    process = subprocess.Popen([str(running), *arguments], stdout=subprocess.DEVNULL)
    try:
        assert run(copy, release, *options) == 1
        said = capsys.readouterr().err
        assert running.name in said and f"process {process.pid}" in said
        assert process.poll() is None
        assert (copy / EXE_IN_COPY).read_text(encoding="utf-8") == program("old")
    finally:
        process.kill()  # this test's own process
        process.wait()


def break_after(monkeypatch: pytest.MonkeyPatch, files: int) -> None:
    replace = os.replace
    done: list[str] = []

    def failing(source: Path, target: Path) -> None:
        if target.suffix not in (".zip", ".json"):
            if len(done) == files:
                raise OSError("the disk broke")
            done.append(target.name)
        replace(source, target)

    monkeypatch.setattr(os, "replace", failing)


@pytest.mark.parametrize("files", [0, 2, 3])
def test_a_break_in_the_middle_is_finished_by_running_again(
    copy: Path, release: Path, files: int, monkeypatch: pytest.MonkeyPatch
) -> None:
    break_after(monkeypatch, files)
    assert run(copy, release, "--yes") == 1
    monkeypatch.undo()
    assert run(copy, release, "--yes") == 0
    assert {k: v for k, v in content(copy).items() if not k.endswith(".renewing")} == (
        RENEWED | OTHER
    )
    assert not list(copy.rglob("*.renewing"))
    assert [p.name for p in copy.glob("*.zip")] == [ZIP]  # the whole former version, not a mix
    assert run(copy, release, "--back", "--yes") == 0
    assert content(copy) == OLD | OTHER


def test_a_break_in_the_middle_can_go_back(
    copy: Path, release: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    break_after(monkeypatch, 3)
    assert run(copy, release, "--yes") == 1
    monkeypatch.undo()
    make(release, {"bin/lib.dll": "another release"})
    assert run(copy, release, "--yes") == 1  # not on top of a half-renewed copy
    break_after(monkeypatch, 1)
    assert run(copy, release, "--back", "--yes") == 1
    monkeypatch.undo()
    assert run(copy, release, "--back", "--yes") == 0
    assert {k: v for k, v in content(copy).items() if not k.endswith(".renewing")} == OLD | OTHER
