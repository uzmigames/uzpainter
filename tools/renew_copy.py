"""Renew a copy of the program from the release folder, or go back to the kept version.

    python -m tools.renew_copy <folder of the copy>                  show what a renewal would do
    python -m tools.renew_copy <folder of the copy> --yes            do it
    python -m tools.renew_copy <folder of the copy> --back [--yes]   put the kept version back

The command never stops a process. `docs/release-folder.md` §4 says what it keeps and checks.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import zipfile
from collections.abc import Callable
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, ClassVar

from tools.program import EXE

REPO_ROOT = Path(__file__).resolve().parents[1]
PROGRAM = f"UzPainter{EXE}"
MANIFEST = "uzpainter-copy.json"
"""The files of the program in the copy, written after each renewal or return."""
JOURNAL = "uzpainter-renewing.json"
"""Present only while files are being replaced: the kept zip and what the copy is becoming."""
STAGED = ".renewing"
KEPT = re.compile(r"UzPainter-[0-9a-f]{8}\.zip")

Version = Callable[[Path], dict[str, Any]]


class Refused(Exception):
    pass


def read_version(program: Path) -> dict[str, Any]:
    try:
        done = subprocess.run(
            [str(program), "--version"], capture_output=True, text=True, timeout=60, check=True
        )
        said: dict[str, Any] = json.loads(done.stdout)
        said["commit"], said["uncommitted_changes"], said["build_mode"]
    except (OSError, subprocess.SubprocessError, ValueError, KeyError, TypeError) as error:
        raise Refused(
            f"{program} --version does not say what it was built from: {error}"
        ) from error
    return said


def processes() -> list[tuple[int, str, str | None]]:
    """(id, name, path of the executable) of each process; no path where the system hides it."""
    found: list[tuple[int, str, str | None]] = []
    if sys.platform == "win32":
        import ctypes
        from ctypes import wintypes

        class Entry(ctypes.Structure):
            _fields_: ClassVar = [
                ("dwSize", wintypes.DWORD),
                ("cntUsage", wintypes.DWORD),
                ("th32ProcessID", wintypes.DWORD),
                ("th32DefaultHeapID", ctypes.c_size_t),
                ("th32ModuleID", wintypes.DWORD),
                ("cntThreads", wintypes.DWORD),
                ("th32ParentProcessID", wintypes.DWORD),
                ("pcPriClassBase", wintypes.LONG),
                ("dwFlags", wintypes.DWORD),
                ("szExeFile", wintypes.WCHAR * 260),
            ]

        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
        kernel.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
        kernel.Process32FirstW.argtypes = [wintypes.HANDLE, ctypes.c_void_p]
        kernel.Process32NextW.argtypes = [wintypes.HANDLE, ctypes.c_void_p]
        kernel.OpenProcess.restype = wintypes.HANDLE
        kernel.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
        kernel.QueryFullProcessImageNameW.argtypes = [
            wintypes.HANDLE,
            wintypes.DWORD,
            wintypes.LPWSTR,
            ctypes.c_void_p,
        ]
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        snapshot = kernel.CreateToolhelp32Snapshot(0x2, 0)  # TH32CS_SNAPPROCESS
        if snapshot == wintypes.HANDLE(-1).value:
            raise Refused("the running processes cannot be listed")
        entry = Entry(dwSize=ctypes.sizeof(Entry))
        more = kernel.Process32FirstW(snapshot, ctypes.byref(entry))
        while more:
            path = None
            handle = kernel.OpenProcess(0x1000, False, entry.th32ProcessID)  # limited query
            if handle:
                name = ctypes.create_unicode_buffer(32768)
                size = wintypes.DWORD(len(name))
                if kernel.QueryFullProcessImageNameW(handle, 0, name, ctypes.byref(size)):
                    path = name.value
                kernel.CloseHandle(handle)
            found.append((entry.th32ProcessID, entry.szExeFile, path))
            more = kernel.Process32NextW(snapshot, ctypes.byref(entry))
        kernel.CloseHandle(snapshot)
    else:
        for process in Path("/proc").iterdir():
            if not process.name.isdigit():
                continue
            try:
                short = (process / "comm").read_text().strip()
            except OSError:
                continue  # it has ended
            try:
                link: str | None = os.readlink(process / "exe").removesuffix(" (deleted)")
            except OSError:
                link = None
            found.append((int(process.name), short, link))
    return found


def refuse_if_running(copy: Path) -> None:
    inside = os.path.normcase(os.path.realpath(copy)) + os.sep
    running = []
    for pid, name, path in processes():
        if path is None:
            if os.path.normcase(name) == os.path.normcase(PROGRAM):
                running.append(f"{name} (process {pid}, its folder cannot be read)")
        elif os.path.normcase(os.path.realpath(path)).startswith(inside):
            running.append(f"{path} (process {pid})")
    if running:
        raise Refused("a program runs from the copy; end it first: " + ", ".join(running))


def sha256(path: Path) -> str:
    with path.open("rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def files_of(folder: Path) -> list[str]:
    return sorted(p.relative_to(folder).as_posix() for p in folder.rglob("*") if p.is_file())


def checked(name: str) -> str:
    """A path read from the copy may only lead into the copy."""
    if Path(name).is_absolute() or Path(name).drive or ".." in Path(name).parts:
        raise Refused(f"a path that leads out of the copy: {name}")
    return name


def read_json(path: Path) -> dict[str, Any]:
    if not path.is_file():
        return {}
    content: dict[str, Any] = json.loads(path.read_text(encoding="utf-8"))
    return content


def write_json(path: Path, content: dict[str, Any]) -> None:
    staged = path.with_name(path.name + STAGED)
    staged.write_text(json.dumps(content, indent=1), encoding="utf-8")
    os.replace(staged, path)


@dataclass
class Plan:
    copy: Path
    program: str
    """The path of the executable inside the copy."""
    new: dict[str, str]
    """Path in the copy to sha256: every file of the program afterwards."""
    changed: list[str] = field(default_factory=list)
    added: list[str] = field(default_factory=list)
    gone: list[str] = field(default_factory=list)
    other: list[str] = field(default_factory=list)

    def compare(self, owned: set[str]) -> None:
        for name, digest in sorted(self.new.items()):
            target = self.copy / name
            if not target.is_file():
                self.added.append(name)
            elif sha256(target) != digest:
                self.changed.append(name)
        self.gone = sorted(n for n in owned - self.new.keys() if (self.copy / n).is_file())
        self.other = [
            name
            for name in files_of(self.copy)
            if name not in self.new
            and name not in owned
            and name not in (MANIFEST, JOURNAL)
            and not KEPT.fullmatch(name)
        ]

    def show(self) -> None:
        for title, names in (
            ("change", self.changed),
            ("new", self.added),
            ("no longer in the release, removed", self.gone),
            ("not of the program, left alone", self.other),
        ):
            # The compiled Python files change with every build and would hide the rest.
            compiled = sum(name.endswith(".pyc") for name in names)
            print(f"{title}: {len(names)}" + (f", {compiled} of them .pyc" if compiled else ""))
            for name in names:
                if not name.endswith(".pyc"):
                    print(f"  {name}")

    def apply(self, content: Callable[[str, Path], None]) -> None:
        """Replace file by file; `content(name, path)` writes the wanted file at `path`."""
        # The executable goes last: until then --version still names the former build.
        for name in sorted(self.changed + self.added, key=lambda n: (n == self.program, n)):
            target = self.copy / name
            target.parent.mkdir(parents=True, exist_ok=True)
            staged = target.with_name(target.name + STAGED)
            content(name, staged)
            os.replace(staged, target)
        for name in self.gone:
            (self.copy / name).unlink()
        wrong = [n for n, d in self.new.items() if sha256(self.copy / n) != d]
        wrong += [n for n in self.gone if (self.copy / n).exists()]
        if wrong:
            raise Refused("these files are not as they should be: " + ", ".join(sorted(wrong)))
        write_json(self.copy / MANIFEST, {"files": self.new})
        (self.copy / JOURNAL).unlink(missing_ok=True)
        print(f"done: {len(self.new)} files compared by sha256")


def program_in(copy: Path) -> str:
    """Where the executable lies in the copy: as Assets3D has it, or as in the release folder."""
    journal = read_json(copy / JOURNAL)
    if journal:
        return checked(journal["program"])
    for name in (f"zig-out/bin/{PROGRAM}", f"bin/{PROGRAM}"):
        if (copy / name).is_file():
            return name
    raise Refused(f"{copy} is not a copy of the program: it holds no {PROGRAM}")


def owned_files(copy: Path) -> set[str]:
    names = set(read_json(copy / MANIFEST).get("files", {}))
    names |= set(read_json(copy / JOURNAL).get("new", {}))
    return {checked(n) for n in names}


def keep(copy: Path, zip_path: Path, names: list[str]) -> None:
    staged = zip_path.with_name(zip_path.name + STAGED)
    with zipfile.ZipFile(staged, "w", zipfile.ZIP_DEFLATED) as archive:
        for name in names:
            archive.write(copy / name, name)
    with zipfile.ZipFile(staged) as archive:
        for name in names:
            if hashlib.sha256(archive.read(name)).hexdigest() != sha256(copy / name):
                raise Refused(f"{name} was not kept as it is; nothing was replaced")
    os.replace(staged, zip_path)


def renew(copy: Path, release: Path, yes: bool, version: Version) -> None:
    built = release / "bin" / PROGRAM
    if not built.is_file():
        raise Refused(f"no release folder at {release}: zig build release -Doptimize=ReleaseFast")
    said = version(built)
    if said["uncommitted_changes"] is not False:
        raise Refused("the release was built with uncommitted changes")
    if not str(said["build_mode"]).startswith("Release"):
        raise Refused(f"the release is not optimized: build mode {said['build_mode']}")

    program = program_in(copy)
    prefix = program.removesuffix(f"bin/{PROGRAM}")
    sources = {
        (prefix + name if name.startswith("bin/") else name): release / name
        for name in files_of(release)
    }
    plan = Plan(copy, program, {name: sha256(path) for name, path in sources.items()})
    journal = read_json(copy / JOURNAL)
    if journal and journal["new"] != plan.new:
        raise Refused(
            "a renewal with another release was interrupted: finish it with that release, "
            "or return with --back"
        )
    owned = owned_files(copy)
    plan.compare(owned)

    kept = sorted(p.name for p in copy.iterdir() if KEPT.fullmatch(p.name))
    zip_name = journal.get("zip") or f"UzPainter-{sha256(copy / program)[:8]}.zip"
    replaces = bool(plan.changed or plan.added or plan.gone)
    older = [n for n in kept if n != zip_name] if replaces or journal else []
    print(f"release: commit {said['commit']}, {said['build_mode']}")
    plan.show()
    if journal:
        print(f"an interrupted renewal is finished; the former version is in {zip_name}")
    elif replaces:
        how = "written over" if zip_name in kept else "written"
        print(f"the version replaced is kept in {zip_name} ({how})")
    for name in older:
        print(f"older kept version, deleted: {name}")
    if not yes:
        print("nothing was done: run again with --yes")
        return

    if replaces and not journal:
        present = sorted(n for n in plan.new.keys() | owned if (copy / n).is_file())
        keep(copy, copy / zip_name, present)
        write_json(copy / JOURNAL, {"zip": zip_name, "program": program, "new": plan.new})

    def fresh(name: str, path: Path) -> None:
        shutil.copy2(sources[name], path)

    plan.apply(fresh)
    for name in older:
        (copy / name).unlink()


def go_back(copy: Path, yes: bool) -> None:
    program = program_in(copy)
    journal = read_json(copy / JOURNAL)
    if journal:
        zip_path = copy / checked(journal["zip"])
    else:
        kept = [p for p in copy.iterdir() if KEPT.fullmatch(p.name)]
        if not kept:
            raise Refused("no kept version in the copy")
        zip_path = max(kept, key=lambda p: p.stat().st_mtime_ns)
    with zipfile.ZipFile(zip_path) as archive:
        old: dict[str, str] = {}
        for info in archive.infolist():
            if not info.is_dir():
                data = archive.read(info)  # a damaged entry fails its CRC here
                old[checked(info.filename)] = hashlib.sha256(data).hexdigest()
        if old.get(program, "")[:8] != zip_path.stem.removeprefix("UzPainter-"):
            raise Refused(f"{zip_path.name} does not hold the executable its name says")
        owned = owned_files(copy)
        plan = Plan(copy, program, old)
        plan.compare(owned)
        print(f"back to the version kept in {zip_path.name}")
        plan.show()
        if not yes:
            print("nothing was done: run again with --back --yes")
            return

        def restore(name: str, path: Path) -> None:
            info = archive.getinfo(name)
            with archive.open(info) as source, path.open("wb") as target:
                shutil.copyfileobj(source, target)
            if os.name != "nt" and info.external_attr >> 16:
                path.chmod((info.external_attr >> 16) & 0o777)

        if plan.changed or plan.added or plan.gone:
            current = {n: sha256(copy / n) for n in sorted(owned) if (copy / n).is_file()}
            if not journal:
                journal = {"zip": zip_path.name, "program": program, "new": current}
                write_json(copy / JOURNAL, journal)
        plan.apply(restore)


def main(argv: list[str] | None = None, version: Version = read_version) -> int:
    parser = argparse.ArgumentParser(prog="python -m tools.renew_copy", description=__doc__)
    parser.add_argument("copy", type=Path, help="folder of the copy")
    parser.add_argument("--release", type=Path, default=REPO_ROOT / "zig-out" / "release")
    parser.add_argument("--back", action="store_true", help="put the kept version back")
    parser.add_argument("--yes", action="store_true", help="do it; without this, only show")
    args = parser.parse_args(argv)
    try:
        if not args.copy.is_dir():
            raise Refused(f"no folder at {args.copy}")
        refuse_if_running(args.copy)
        if args.back:
            go_back(args.copy, args.yes)
        else:
            renew(args.copy, args.release, args.yes, version)
    except (Refused, OSError, zipfile.BadZipFile) as error:
        print(f"renew_copy: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
