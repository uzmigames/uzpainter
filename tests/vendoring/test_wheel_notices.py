"""`NOTICES.txt` of the native wheels (`tools/vendoring/wheel_notices.py`): it lists what the pinned
wheels link and gives a licence text for each."""

from __future__ import annotations

from pathlib import Path

from tools.vendoring.wheel_notices import NOTICES, components, problems
from tools.vendoring.wheels import FOLDER, WHEELS

REPO_ROOT = Path(__file__).resolve().parents[2]


def test_the_notices_list_what_the_wheels_link() -> None:
    assert problems(REPO_ROOT) == []
    parts = components(REPO_ROOT)
    known = {(c.name, c.wheel) for c in parts}
    assert {("openssl", "cryptography"), ("libffi", "cffi"), ("pyo3", "pydantic_core")} <= known
    rust = {c.wheel for c in parts if c.name == "rust-std"}
    assert rust == {"cryptography", "pydantic_core", "rpds_py"}
    assert {c.wheel for c in parts} | {"pywin32"} == {w.project for w in WHEELS if w.native}


def test_every_component_has_its_licence_text() -> None:
    text = (REPO_ROOT / FOLDER / NOTICES).read_text(encoding="utf-8")
    titles = {
        name
        for line in text.splitlines()
        if line.startswith("Licence of ")
        for name in line.removeprefix("Licence of ").split(", ")
    }
    # The two crates below publish no licence file; they are for UEFI and WebAssembly targets.
    without = {f"{c.name} {c.version}" for c in components(REPO_ROOT)} - titles
    assert without == {"r-efi 5.2.0", "wit-bindgen-rt 0.39.0"}
