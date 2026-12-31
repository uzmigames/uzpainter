"""Open tasks are found in a developer's folder and in the flat layout."""

from __future__ import annotations

import json
from pathlib import Path

import pytest

from tools.planning.acceptance_graph import check
from tools.planning.open_tasks import open_tasks

REPO_ROOT = Path(__file__).resolve().parents[2]


def write_task(folder: Path, text: str = "- [ ] 1.1 Open\n") -> Path:
    folder.mkdir(parents=True)
    path = folder / "tasks.md"
    path.write_text(text, encoding="utf-8")
    return path


def test_both_layouts_are_read(tmp_path: Path) -> None:
    tasks = tmp_path / ".rulebook" / "tasks"
    owned = write_task(tasks / "jane" / "phase1.1_owned")
    flat = write_task(tasks / "phase1.2_flat")
    assert open_tasks(tmp_path) == {"phase1.1_owned": owned, "phase1.2_flat": flat}


def test_a_task_in_two_folders_is_refused(tmp_path: Path) -> None:
    tasks = tmp_path / ".rulebook" / "tasks"
    write_task(tasks / "jane" / "phase1.1_same")
    write_task(tasks / "phase1.1_same")
    with pytest.raises(ValueError, match=r"phase1\.1_same is in two folders"):
        open_tasks(tmp_path)


def test_the_acceptance_graph_reads_a_developers_tasks(tmp_path: Path) -> None:
    (tmp_path / ".rulebook" / "archive").mkdir(parents=True)
    write_task(
        tmp_path / ".rulebook" / "tasks" / "jane" / "phase1.1_loop",
        "- [ ] 1.1 Prerequisites accepted: phase1.1_loop\n",
    )
    problems, _ = check(tmp_path)
    assert problems == [
        "acceptance cycle: phase1.1_loop -> phase1.1_loop "
        "(accepted, .rulebook/tasks/jane/phase1.1_loop/tasks.md:1)"
    ]


def test_every_open_task_of_the_repository_is_found() -> None:
    """A reader that misses the layout sees no task and passes every check on them."""
    metadata = (REPO_ROOT / ".rulebook" / "tasks").rglob(".metadata.json")
    recorded = {path.parent.name for path in metadata if json.loads(path.read_text("utf-8"))}
    assert set(open_tasks(REPO_ROOT)) == recorded
