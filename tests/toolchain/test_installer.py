"""The MSI of `tools/installer/` (`docs/release-folder.md`): it carries the release folder file by
file, and its version, licence text and release page agree with the repository. The release
workflow installs and removes the real one; here its files are only taken out, which needs no
administrator."""

from __future__ import annotations

import hashlib
import re
import subprocess
from pathlib import Path

import pytest

REPO_ROOT = Path(__file__).resolve().parents[2]
RELEASE = REPO_ROOT / "zig-out" / "release"


def text(path: str) -> str:
    return (REPO_ROOT / path).read_text(encoding="utf-8")


def version() -> str:
    found = re.search(r'\.version = "([0-9.]+)"', text("build.zig.zon"))
    assert found is not None
    return found[1]


def hashes(folder: Path) -> dict[str, str]:
    return {
        p.relative_to(folder).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
        for p in folder.rglob("*")
        if p.is_file()
    }


def test_one_version_everywhere() -> None:
    assert f'kAppVersion = "{version()}"' in text("src/python/session.h")
    assert f'\nversion = "{version()}"\n' in text("pyproject.toml")


def test_the_licence_shown_is_the_licence() -> None:
    body = text("tools/installer/License.rtf").split("\n", 1)[1].rstrip().removesuffix("}")
    shown = body.replace("\\par\n", "\n").replace("\\{", "{").replace("\\}", "}")
    assert shown.replace("\\\\", "\\").strip() == text("LICENSE").strip()


def test_the_release_page_shows_pictures_that_exist() -> None:
    pictures = re.findall(r"\{\{TAG\}\}/(docs/media/[\w.-]+)", text(".github/release-notes.md"))
    pictures += re.findall(r'src="(docs/media/[\w.-]+)"', text("README.md"))
    assert pictures
    assert [p for p in pictures if not (REPO_ROOT / p).is_file()] == []


def test_the_msi_holds_the_release_folder(tmp_path: Path) -> None:
    """Reads the MSI `dotnet build tools/installer/UzPainter.wixproj -c Release` left in zig-out."""
    msi = REPO_ROOT / "zig-out" / "installer" / f"UzPainter-{version()}-windows-x64.msi"
    if not msi.is_file() or not RELEASE.is_dir():
        pytest.skip("needs a built zig-out/release and its MSI")
    taken = subprocess.run(
        f'msiexec /a "{msi}" /qn TARGETDIR="{tmp_path / "files"}"', timeout=600, check=False
    )
    assert taken.returncode == 0
    (program,) = (tmp_path / "files").rglob("UzPainter.exe")
    assert program.parent.parent.name == "UzPainter"
    assert hashes(program.parent.parent) == hashes(RELEASE)
