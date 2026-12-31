"""The snapshot commands of the installed program: only `assets bind-snapshot` is left."""

from __future__ import annotations

import subprocess
from pathlib import Path

import pytest

from tools.program import EXE


def assets(painter_bin: Path, *arguments: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [str(painter_bin / f"UzPainter{EXE}"), "assets", *arguments],
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )


@pytest.mark.parametrize("command", ["snapshot", "import-filter-observation"])
def test_a_removed_command_is_a_usage_error_and_leaves_the_project(
    painter_bin: Path, tmp_path: Path, command: str
) -> None:
    project = tmp_path / "project.uzp"
    project.write_bytes(b"left alone")
    result = assets(painter_bin, command, str(project), "--request", str(tmp_path / "none.json"))
    assert result.returncode == 2, result.stdout + result.stderr
    assert "usage: UzPainter" in result.stderr
    assert project.read_bytes() == b"left alone"
    assert not (painter_bin / "python" / "uzpainter_snapshot").exists()


def test_bind_snapshot_is_still_offered(painter_bin: Path) -> None:
    result = assets(painter_bin, "bind-snapshot")
    assert result.returncode == 2
    assert "bind-snapshot" in result.stderr
