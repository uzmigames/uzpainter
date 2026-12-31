"""The naming rule: only the neutral names may separate a document from its audited blob."""

from __future__ import annotations

from pathlib import Path

import pytest

from tests.sources.conftest import IndexBuilder, Sandbox
from tools.sources import git
from tools.sources.check import INDEX_PATH, citation_check, revision_check
from tools.sources.index import load_index, parse_index
from tools.sources.naming import NAMING_PATH, Naming, load_naming, parse_naming

RULE = r"""# Policy

## 7. Public addresses of the consulted sources

| ID | Title | Retrieval | Address |
|---|---|---|---|
| A-X | Pages | — | https://acme.example/a ; https://acme.example/b |

## 8. Naming table

Names: `Acme`, `Brush`. More text.

| Audited text | Present text |
|---|---|
| `Acme` | `vendor`, `the vendor` |
| `an Acme` | `a vendor` |
| `Acme Brush` | `the reference program`, `reference` |
| `acme-notes` | `reference-notes` |
| `C:\Acme\Brush` | `<reference install>` |
"""

OLD_PATH = "docs/analysis/topic/01-acme-notes.md"
PATH = "docs/analysis/topic/01-reference-notes.md"
AUDITED = "# Notes\n\nAcme Brush stores 16 bits, by an Acme page.\nThe limit is 8.\n"
PRESENT = "# Notes\n\nthe reference program stores 16 bits, by a vendor page.\nThe limit is 8.\n"


@pytest.fixture
def naming() -> Naming:
    return parse_naming(RULE)


@pytest.mark.parametrize(
    ("audited", "present"),
    [
        (AUDITED, PRESENT),
        (AUDITED, AUDITED),
        ("Acme Brush", "vendor Brush"),
        ("See [Acme Brush help](https://acme.example/b).", "See the reference program help."),
        ("(Acme)", "(the vendor)"),
        (OLD_PATH, PATH),
    ],
)
def test_naming_changes_are_admitted(naming: Naming, audited: str, present: str) -> None:
    assert naming.admits(audited, present)


@pytest.mark.parametrize(
    ("audited", "present", "offset"),
    [
        ("Acme stores 16 bits", "the vendor stores 8 bits", 12),
        ("Acme stores it", "the vendor stores it now", 14),
        ("Acme stores it now", "the vendor stores it", 14),
        ("Acmeist art", "vendorist art", 0),
        ("Acme", "somebody", 0),
        ("[page](https://other.example/)", "page", 0),
        ("a vendor page", "Acme page", 0),
    ],
)
def test_other_changes_are_located(naming: Naming, audited: str, present: str, offset: int) -> None:
    assert naming.first_difference(audited, present) == offset


def test_a_row_without_a_declared_name_is_refused() -> None:
    naming = parse_naming(RULE + "| `16 bits` | `8 bits` |\n")
    assert "16 bits" not in naming.names
    assert len(naming.problems) == 1


def test_install_folder_is_read_from_the_table(naming: Naming) -> None:
    assert naming.install_folder() == "C:\\Acme\\Brush"
    assert Naming({}).install_folder() is None


def test_without_the_table_no_change_is_admitted(tmp_path: Path) -> None:
    naming = load_naming(tmp_path)
    assert naming.admits("Acme", "Acme")
    assert not naming.admits("Acme", "vendor")


def renamed_sandbox(sandbox: Sandbox, build_index: IndexBuilder, present: str) -> str:
    """An analysis audited under its old name and text, then renamed; returns the index text."""
    sandbox.write(OLD_PATH, "draft\n")
    sandbox.commit()
    draft = sandbox.blob(OLD_PATH)
    sandbox.write(OLD_PATH, AUDITED)
    commit = sandbox.commit()
    blob = sandbox.blob(OLD_PATH)
    (sandbox.root / OLD_PATH).unlink()
    sandbox.write(PATH, present)
    sandbox.write(NAMING_PATH, RULE)
    sandbox.write("docs/architecture/01-x.md", f"Source: `{PATH}`.\n")
    return build_index(cleared=[(PATH, blob, commit)], uncleared=[(PATH, draft)])


def test_a_renamed_audited_file_passes_both_checks(
    sandbox: Sandbox, build_index: IndexBuilder
) -> None:
    index = parse_index(renamed_sandbox(sandbox, build_index, PRESENT))
    assert citation_check(sandbox.root, index) == []
    assert revision_check(sandbox.root, index) == []


def test_a_changed_fact_is_reported_with_its_audited_line(
    sandbox: Sandbox, build_index: IndexBuilder
) -> None:
    index = parse_index(
        renamed_sandbox(sandbox, build_index, PRESENT.replace("limit is 8", "limit is 9"))
    )
    problems = [str(p) for p in citation_check(sandbox.root, index)]
    assert len(problems) == 1 and "from line 4 of that revision" in problems[0]


def test_an_unrelated_rename_is_not_the_audited_file(
    sandbox: Sandbox, build_index: IndexBuilder
) -> None:
    text = renamed_sandbox(sandbox, build_index, PRESENT).replace(PATH, "docs/analysis/topic/02.md")
    problems = [str(p) for p in revision_check(sandbox.root, parse_index(text))]
    assert any("is None, not" in p for p in problems)
    assert any("is not a revision of topic/02.md" in p for p in problems)


def test_the_published_table_is_valid_and_its_ids_are_indexed(repo_root: Path) -> None:
    naming = load_naming(repo_root)
    assert naming.problems == () and naming.names and naming.addresses
    assert naming.install_folder() is not None
    ids = {e.entry_id for e in load_index(repo_root / INDEX_PATH).entries}
    text = (repo_root / NAMING_PATH).read_text(encoding="utf-8")
    section = text.split("## 7. ", 1)[1].split("\n## ", 1)[0]
    cited = {line.split("|")[1].strip() for line in section.splitlines() if line.startswith("| A-")}
    assert cited and cited <= ids


def test_the_audited_blobs_are_not_repinned(repo_root: Path) -> None:
    """The index keeps the audited blob, which still spells a name its present file does not."""
    naming = load_naming(repo_root)
    renamed = [
        c
        for c in load_index(repo_root / INDEX_PATH).clearances
        if git.object_at(repo_root, c.commit, f"docs/analysis/{c.path}") is None
    ]
    assert renamed
    for clearance in renamed:
        audited = git.blob_text(repo_root, clearance.blob) or ""
        assert any(name in audited for name in naming.names)
