"""The symbols of the Python API whose documented object is known (`documented_symbols.json`)."""

from __future__ import annotations

import json
from functools import cache
from pathlib import Path

SYMBOLS_PATH = Path(__file__).resolve().parent / "documented_symbols.json"


@cache
def documented_symbols(path: Path = SYMBOLS_PATH) -> dict[str, dict[str, str]]:
    data = json.loads(path.read_text(encoding="utf-8"))
    symbols: dict[str, dict[str, str]] = data["symbols"]
    return symbols
