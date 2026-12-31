"""`zig build release` and `UzPainter.exe --version` (`docs/release-folder.md`; task
phase6_release-folder): the folder users run holds the program and nothing of a developer's
machine, says which sources it was built from, and works with only Windows around it."""

from __future__ import annotations

import json
import os
import shutil
import subprocess
from pathlib import Path
from typing import Any

import pytest

from tests.supervisor.test_paint_plan import plan as plan
from tools.toolchain.dll_closure import check_folder

REPO_ROOT = Path(__file__).resolve().parents[2]
# Lists what the process of a finished paint has loaded, and where it looks for Python modules.
LOADED = """
import ctypes, json, sys
from ctypes import wintypes
import uzpainter_native
uzpainter_native.project.open(sys.argv[1])
kernel, api = ctypes.WinDLL("kernel32"), ctypes.WinDLL("psapi")
kernel.GetCurrentProcess.restype = wintypes.HANDLE
HANDLE, DWORD, pointer = wintypes.HANDLE, wintypes.DWORD, ctypes.c_void_p
api.EnumProcessModules.argtypes = [HANDLE, pointer, DWORD, pointer]
api.GetModuleFileNameExW.argtypes = [HANDLE, wintypes.HMODULE, wintypes.LPWSTR, DWORD]
modules, needed = (wintypes.HMODULE * 1024)(), DWORD()
name = ctypes.create_unicode_buffer(1024)
process = kernel.GetCurrentProcess()
assert api.EnumProcessModules(process, modules, ctypes.sizeof(modules), ctypes.byref(needed))
paths = []
for module in modules[: needed.value // ctypes.sizeof(wintypes.HMODULE)]:
    api.GetModuleFileNameExW(process, module, name, 1024)
    paths.append(name.value)
with open(sys.argv[2], "w", encoding="utf-8") as out:
    json.dump({"modules": paths, "path": sys.path}, out)
"""


@pytest.fixture(scope="session")
def release(tmp_path_factory: pytest.TempPathFactory) -> Path:
    """The folder of a fresh `zig build release`, with a file of an earlier build left in it."""
    zig = shutil.which("zig")
    if zig is None:
        pytest.skip("zig is not on PATH; the release folder cannot be built")
    prefix = tmp_path_factory.mktemp("release")
    (prefix / "release" / "bin").mkdir(parents=True)
    (prefix / "release" / "bin" / "old.dll").write_bytes(b"")
    build = subprocess.run(
        [zig, "build", "release", "-Doptimize=ReleaseFast", "--prefix", str(prefix)],
        cwd=REPO_ROOT,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=3600,
        check=False,
    )
    assert build.returncode == 0, build.stdout + build.stderr
    assert [p.name for p in prefix.iterdir()] == ["release"]
    return prefix / "release"


def bare(folder: Path, *command: str) -> subprocess.CompletedProcess[str]:
    """Runs the program with Windows alone around it: no PATH of the person, no Python, no SDK."""
    windows = os.environ["SYSTEMROOT"]
    folder.joinpath("home").mkdir(exist_ok=True)
    home = str(folder / "home")
    environment = {"SystemRoot": windows, "PATH": rf"{windows}\System32"}
    environment |= dict.fromkeys(("TEMP", "TMP", "LOCALAPPDATA", "APPDATA", "USERPROFILE"), home)
    return subprocess.run(
        command,
        cwd=home,
        env=environment,
        capture_output=True,
        text=True,
        encoding="utf-8",
        timeout=300,
        check=False,
    )


def test_the_folder_holds_what_users_run(release: Path) -> None:
    assert {p.name for p in release.iterdir()} == {
        "LICENSE",
        "NOTICE",
        "LICENSES",
        "MICROSOFT-TERMS.txt",
        "adapters",
        "bin",
    }
    files = [p.relative_to(release).as_posix() for p in release.rglob("*") if p.is_file()]
    assert [f for f in files if f.endswith((".pdb", ".lib")) and "site-packages" not in f] == []
    programs = [f for f in files if f.endswith(".exe") and "site-packages" not in f]
    assert programs == ["bin/UzPainter.exe"]
    assert not {"bin/old.dll", "bin/dxil.dll", "bin/D3D12/d3d12SDKLayers.dll"} & set(files)
    assert {"bin/capabilities.json", "bin/D3D12/D3D12Core.dll", "adapters/assets3d/client.py"} <= {
        *files
    }
    assert check_folder(release / "bin").problems == []


def test_every_package_brings_its_licence(release: Path) -> None:
    """Every one but those only the Linux build uses (decision 443)."""
    linux = {"cpython-linux", "dxc-linux", "embree-linux", "freetype", "x11", "xorgproto"}
    packages = {p.name for p in (REPO_ROOT / "thirdparty").iterdir() if p.is_dir()} - linux
    assert {p.name for p in (release / "LICENSES").iterdir()} == packages
    for package in packages:
        assert any((release / "LICENSES" / package).rglob("*.*")), package


def test_the_program_says_which_sources_it_is(release: Path, tmp_path: Path) -> None:
    reply = bare(tmp_path, str(release / "bin" / "UzPainter.exe"), "--version")
    assert reply.returncode == 0, reply.stderr
    version: dict[str, Any] = json.loads(reply.stdout)
    assert version["build_mode"] == "ReleaseFast"
    assert version["production_profile"] == "uzp-production-1"
    known = subprocess.run(
        ["git", "cat-file", "-t", version["commit"]],
        cwd=REPO_ROOT,
        capture_output=True,
        check=False,
    )
    assert known.stdout.strip() == b"commit"
    assert isinstance(version["uncommitted_changes"], bool)


def test_the_folder_works_with_windows_alone(
    release: Path,
    tmp_path: Path,
    plan: dict[str, Any],  # noqa: F811
) -> None:
    exe, project = str(release / "bin" / "UzPainter.exe"), tmp_path / "plane.uzp"
    before = {p: p.stat().st_mtime_ns for p in release.rglob("*")}
    checked = bare(tmp_path, exe, "selftest", "--no-gpu", "--out-dir", str(tmp_path))
    assert checked.returncode == 0, checked.stdout + checked.stderr
    (tmp_path / "plan.json").write_text(json.dumps(plan), encoding="utf-8")
    painted = bare(tmp_path, exe, "paint", str(tmp_path / "plan.json"), "--out", str(project))
    assert painted.returncode == 0, painted.stdout + painted.stderr
    maps = bare(tmp_path, exe, "maps", str(project), "--out", str(tmp_path / "maps"))
    assert maps.returncode == 0, maps.stdout + maps.stderr
    assert any((tmp_path / "maps").rglob("*BaseColor.png"))

    (tmp_path / "loaded.py").write_text(LOADED, encoding="utf-8")
    listed = tmp_path / "loaded.json"
    ran = bare(tmp_path, exe, "run", str(tmp_path / "loaded.py"), str(project), str(listed))
    assert ran.returncode == 0, ran.stdout + ran.stderr
    loaded = json.loads(listed.read_text(encoding="utf-8"))
    homes = (str(release).lower(), os.environ["SYSTEMROOT"].lower())
    assert [m for m in loaded["modules"] if not m.lower().startswith(homes)] == []
    assert [
        p for p in loaded["path"] if not p.lower().startswith((homes[0], str(tmp_path).lower()))
    ] == []
    assert {p: p.stat().st_mtime_ns for p in release.rglob("*")} == before
