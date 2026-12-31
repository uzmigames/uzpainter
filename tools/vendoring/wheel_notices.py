"""The licences of the code linked into the native wheels (`docs/licensing-and-clean-room.md` §3):
the Rust crates and the C libraries inside the `.pyd` and `.so` files of
`thirdparty/python-wheels/`, whose notices the wheels do not carry.

    python -m tools.vendoring.wheel_notices write
    python -m tools.vendoring.wheel_notices check

`write` reads the SBOMs of the wheels, downloads each component in the version they name, checks its
SHA-256 where the SBOM or the table below has one, and writes the licence files into `NOTICES.txt`;
`check` compares the list at the top of that file with the SBOMs, without the network.
"""

from __future__ import annotations

import argparse
import hashlib
import io
import json
import re
import tarfile
import urllib.error
import urllib.request
import zipfile
from collections.abc import Sequence
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path
from typing import Any

from tools.vendoring.wheels import FOLDER, WHEELS

NOTICES = "NOTICES.txt"
LICENCE_NAME = re.compile(r"(licen[cs]e|copying|copyright|notice|unlicense)[^/]*$", re.IGNORECASE)
RUSTC = re.compile(rb"rustc[/\\]([0-9a-f]{40})[/\\]")
RULE = "=" * 100


@dataclass(frozen=True)
class Component:
    name: str
    version: str
    licence: str
    wheel: str
    url: str
    sha256: str | None = None

    @property
    def line(self) -> str:
        return f"{self.name} {self.version} | {self.licence} | {self.wheel}"


def _rust(url: str, sha: str) -> str:
    return f"https://raw.githubusercontent.com/rust-lang/rust/{sha}/{url}"


def components(root: Path) -> list[Component]:
    """What the native wheels link: every component their SBOMs name (crates used only to build are
    `excluded` there), the Rust standard library, and libffi, which cffi has no SBOM for."""
    found: list[Component] = []
    for wheel in WHEELS:
        if not wheel.native:
            continue
        with zipfile.ZipFile(root / FOLDER / wheel.filename) as archive:
            names = archive.namelist()
            for name in (n for n in names if "/sboms/" in n and n.endswith(".json")):
                sbom: dict[str, Any] = json.loads(archive.read(name))
                for part in sbom["components"]:
                    if part.get("scope") == "excluded" or "download_url=file://" in part["purl"]:
                        continue  # a build tool, or a crate of the wheel's own source
                    found.append(_component(part, wheel.project))
            commits = {
                m.decode()
                for n in names
                if n.endswith((".pyd", ".so"))
                for m in RUSTC.findall(archive.read(n))
            }
            found += [
                Component("rust-std", commit, "MIT OR Apache-2.0", wheel.project, _rust("", commit))
                for commit in sorted(commits)
            ]
        if wheel.project == "cffi":
            found.append(
                Component(
                    "libffi",
                    f"of cffi {wheel.version}",
                    "MIT",
                    wheel.project,
                    "https://raw.githubusercontent.com/python-cffi/cffi/"
                    f"v{wheel.version}/src/c/libffi_x86_x64/LICENSE",
                )
            )
    return sorted(set(found), key=lambda c: (c.name, c.version, c.wheel))


def _component(part: dict[str, Any], wheel: str) -> Component:
    name, version = str(part["name"]), str(part["version"])
    licences = [
        x.get("expression") or x["license"].get("id") or x["license"].get("name")
        for x in part.get("licenses", [])
    ]
    digest = next((h["content"] for h in part.get("hashes", []) if h["alg"] == "SHA-256"), None)
    if part["purl"].startswith("pkg:generic/openssl@"):
        text = f"https://raw.githubusercontent.com/openssl/openssl/openssl-{version}/LICENSE.txt"
        return Component(name, version, "Apache-2.0", wheel, text)
    url = f"https://static.crates.io/crates/{name}/{version}/download"
    return Component(name, version, " AND ".join(licences), wheel, url, digest)


def _download(url: str) -> bytes:
    request = urllib.request.Request(url, headers={"User-Agent": "uzpainter-vendoring"})
    try:
        with urllib.request.urlopen(request, timeout=60) as response:
            data: bytes = response.read()
    except urllib.error.HTTPError as error:
        raise ValueError(f"{url}: {error}") from error
    return data


def licence_texts(component: Component) -> list[str]:
    if component.name == "rust-std":
        files = ("COPYRIGHT", "LICENSE-MIT", "LICENSE-APACHE")
        return [_text(_download(component.url + f)) for f in files]
    data = _download(component.url)
    if not component.url.endswith("/download"):
        return [_text(data)]
    if component.sha256 is None or hashlib.sha256(data).hexdigest() != component.sha256:
        raise ValueError(f"{component.url} is not the file the SBOM names")
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as archive:
        members = [m for m in archive.getmembers() if m.isfile() and LICENCE_NAME.search(m.name)]
        members = [m for m in members if not m.name.endswith((".rs", ".py", ".toml", ".json"))]
        files_read = [archive.extractfile(m) for m in sorted(members, key=lambda m: m.name)]
        return [_text(f.read()) for f in files_read if f is not None]


def _text(data: bytes) -> str:
    lines = data.decode("utf-8", errors="replace").replace("\r\n", "\n").split("\n")
    return "\n".join(line.rstrip() for line in lines).strip("\n")


def header(parts: Sequence[Component]) -> str:
    return "\n".join(
        [
            "Code linked into the native Python wheels of UzPainter, with its licences.",
            "Written by `python -m tools.vendoring.wheel_notices write` from the wheels' SBOMs.",
            "",
            "Component | licence | wheel",
            *(c.line for c in parts),
            "",
        ]
    )


def render(parts: Sequence[Component]) -> str:
    with ThreadPoolExecutor(8) as pool:
        texts = list(pool.map(licence_texts, parts))
    users: dict[str, list[str]] = {}
    for part, found in zip(parts, texts, strict=True):
        for text in found:
            names = users.setdefault(text, [])
            if f"{part.name} {part.version}" not in names:
                names.append(f"{part.name} {part.version}")
    without = sorted({c.line for c, t in zip(parts, texts, strict=True) if not t})
    out = [header(parts)]
    if without:
        out.append("These name their licence and carry no text of it; the texts are below:\n")
        out += [*without, ""]
    for text, names in users.items():
        out += [RULE, "Licence of " + ", ".join(names), RULE, "", text, ""]
    return "\n".join(out)


def problems(root: Path) -> list[str]:
    path = root / FOLDER / NOTICES
    if not path.is_file():
        return [f"{FOLDER}/{NOTICES}: missing"]
    if not path.read_text(encoding="utf-8").startswith(header(components(root))):
        return [f"{FOLDER}/{NOTICES}: does not list the components of the pinned wheels"]
    return []


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="python -m tools.vendoring.wheel_notices")
    parser.add_argument("action", choices=("write", "check"))
    parser.add_argument("--repo-root", type=Path, default=Path.cwd())
    args = parser.parse_args(argv)
    if args.action == "write":
        text = render(components(args.repo_root))
        (args.repo_root / FOLDER / NOTICES).write_bytes(text.encode("utf-8"))
    found = problems(args.repo_root)
    print("\n".join(found) if found else f"{FOLDER}/{NOTICES}: current")
    return 1 if found else 0


if __name__ == "__main__":
    raise SystemExit(main())
