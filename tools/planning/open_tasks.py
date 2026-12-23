"""Where the open rulebook tasks are on disk.

Rulebook's team mode keeps a task in `.rulebook/tasks/<handle>/<id>/`; a task nobody owns yet, or
a project without the mode, keeps it in `.rulebook/tasks/<id>/`. Task ids are unique in both.
"""

from __future__ import annotations

from pathlib import Path


def open_tasks(root: Path) -> dict[str, Path]:
    """Task id -> its `tasks.md`, by id, for every open task of the repository at `root`."""
    folder = root / ".rulebook" / "tasks"
    found: dict[str, Path] = {}
    for path in [*folder.glob("*/tasks.md"), *folder.glob("*/*/tasks.md")]:
        task = path.parent.name
        if task in found:
            raise ValueError(f"task {task} is in two folders: {found[task]} and {path}")
        found[task] = path
    return dict(sorted(found.items()))


def known_tasks(root: Path) -> set[str]:
    """The id of every task of the repository at `root`, open or archived."""
    archive = (root / ".rulebook" / "archive").glob("????-??-??-*/tasks.md")
    return set(open_tasks(root)) | {path.parent.name.split("-", 3)[-1] for path in archive}
