"""The bake defaults table, `assets/defaults/baking.json` (`docs/architecture/06-baking.md` §2):
its reading, and `check_model`, which compares the native model's dump
(`uzp-baking-project-tests catalog <file>`) with it."""

from __future__ import annotations

import json
from collections.abc import Mapping
from pathlib import Path
from typing import Any

TABLE = Path(__file__).resolve().parents[2] / "assets" / "defaults" / "baking.json"
SCHEMA = "uzpainter/baking-defaults/1"
USAGES = (
    "Normal",
    "WorldSpaceNormal",
    "ID",
    "AO",
    "Curvature",
    "Position",
    "Thickness",
    "Height",
    "BentNormals",
    "Opacity",
)
STATE_OUTPUTS = {
    "curvature_method": "baking/get_curvature_method",
    "enabled_bakers": "baking/get_enabled_bakers",
    "textureset_enabled": "baking/is_textureset_enabled",
}


def load_table(path: Path = TABLE) -> dict[str, Any]:
    table: dict[str, Any] = json.loads(path.read_text(encoding="utf-8"))
    if table.get("schema") != SCHEMA:
        raise ValueError(f"{path}: schema is not {SCHEMA}")
    return table


def groups(table: Mapping[str, Any]) -> list[tuple[str, list[dict[str, Any]]]]:
    """`(output_id, entries)` of `common()` and of every baker, in the capture's order."""
    out = [("baking/common", list(table["common"]))]
    out += [(f"baking/baker/{usage}", list(table["bakers"][usage])) for usage in USAGES]
    return out


def same(a: Any, b: Any) -> bool:
    """JSON equality that keeps bool, int and float apart (`True != 1`), with exact floats."""
    if isinstance(a, bool) or isinstance(b, bool):
        return type(a) is type(b) and a == b
    if isinstance(a, float) or isinstance(b, float):
        return isinstance(a, (int, float)) and isinstance(b, (int, float)) and float(a) == float(b)
    if isinstance(a, list) and isinstance(b, list):
        return len(a) == len(b) and all(same(x, y) for x, y in zip(a, b, strict=True))
    if isinstance(a, dict) and isinstance(b, dict):
        return a.keys() == b.keys() and all(same(a[k], b[k]) for k in a)
    return type(a) is type(b) and a == b


def check_model(table: Mapping[str, Any], model: Mapping[str, Any]) -> list[str]:
    """Every difference between the native model's dump and the table."""
    problems: list[str] = []
    for output_id, entries in groups(table):
        name = output_id.rsplit("/", 1)[1]
        dumped = model["common"] if output_id == "baking/common" else model["bakers"].get(name, [])
        if [e["short_name"] for e in dumped] != [e["short_name"] for e in entries]:
            problems.append(f"model {output_id}: the keys or their order differ")
            continue
        for entry, got in zip(entries, dumped, strict=True):
            for field in (
                "name",
                "label",
                "widget_type",
                "type",
                "enum_values",
                "range",
                "default",
                "initial_value",
                "initial_by_resolution",
            ):
                if not same(
                    entry.get(field, {} if field in ("enum_values", "range") else None),
                    got.get(field, {} if field in ("enum_values", "range") else None),
                ):
                    problems.append(f"model {output_id} {entry['short_name']}: {field} differs")
    for name in STATE_OUTPUTS:
        if not same(
            table["texture_set_state"][name]["default"], model["texture_set_state"].get(name)
        ):
            problems.append(f"model texture_set_state {name}: differs")
    return problems
