"""The certified editable domain a procedural asset's record declares: its parameters, seeds, inputs
and output, parsed strictly, with the check of parameter values the family tests use."""

from __future__ import annotations

import math
from collections.abc import Mapping
from dataclasses import dataclass
from fractions import Fraction
from typing import Any


class DomainError(Exception):
    """A malformed domain."""


@dataclass(frozen=True)
class Refusal:
    """A value outside the certified domain: the field, its value and the certified range."""

    field: str
    value: Any
    certified: Any

    def __str__(self) -> str:
        return (
            f"outside certified domain: {self.field} = {self.value!r}, certified {self.certified!r}"
        )


def _need(condition: bool, message: str) -> None:
    if not condition:
        raise DomainError(message)


def _number(value: Any) -> bool:
    return (
        isinstance(value, int | float)
        and not isinstance(value, bool)
        and (not isinstance(value, float) or math.isfinite(value))
    )


def _param_number(value: Any) -> bool:
    return _number(value) and (not isinstance(value, int) or -(1 << 63) <= value < (1 << 63))


def _param(value: Any) -> bool:
    if isinstance(value, bool | str):
        return True
    if _param_number(value):
        return True
    if isinstance(value, list):
        return 2 <= len(value) <= 4 and all(_param_number(part) for part in value)
    if isinstance(value, dict):
        return (
            set(value) == {"type", "working_space", "components", "alpha"}
            and value["type"] == "color"
            and isinstance(value["working_space"], str)
            and bool(value["working_space"])
            and isinstance(value["components"], list)
            and len(value["components"]) == 3
            and all(_param_number(part) for part in value["components"])
            and (value["alpha"] is None or _param_number(value["alpha"]))
        )
    return False


class Domain:
    """The certified editable domain an asset declares before calibration (decision 222 §1)."""

    def __init__(self, document: Any) -> None:
        _need(isinstance(document, dict), "domain: not an object")
        self.document = document
        parameters = document.get("parameters")
        _need(isinstance(parameters, dict), "domain.parameters: not an object")
        self.ranges: dict[str, tuple[Fraction, Fraction]] = {}
        self.sets: dict[str, list[Any]] = {}
        for name, rule in parameters.items():
            _need(isinstance(rule, dict) and len(rule) == 1, f"domain.parameters.{name}")
            if "range" in rule:
                low, high = rule["range"]
                _need(_number(low) and _number(high) and low < high, f"domain {name}: range")
                self.ranges[name] = (Fraction(low), Fraction(high))
            else:
                _need(isinstance(rule.get("set"), list) and bool(rule["set"]), f"domain {name}")
                _need(
                    all(_param(value) for value in rule["set"]),
                    f"domain {name}: invalid parameter value",
                )
                self.sets[name] = list(rule["set"])
        self.constraints = document.get("constraints", [])
        _need(isinstance(self.constraints, list), "domain.constraints: not a list")
        for constraint in self.constraints:
            _need(
                isinstance(constraint, dict)
                and isinstance(constraint.get("coefficients"), dict)
                and all(name in self.ranges for name in constraint["coefficients"])
                and all(_number(c) for c in constraint["coefficients"].values())
                and _number(constraint.get("max")),
                f"domain constraint {constraint!r}: coefficients over ranged parameters and a max",
            )
        seeds = document.get("seeds")
        _need(isinstance(seeds, dict), "domain.seeds")
        self.seed_policy = seeds.get("policy")
        _need(self.seed_policy in ("any_u32", "listed"), "domain.seeds.policy: any_u32 or listed")
        self.seeds = seeds.get("seeds", []) if self.seed_policy == "listed" else []
        geometry = document.get("geometry")
        _need(isinstance(geometry, dict), "domain.geometry")
        self.mesh_classes = geometry.get("mesh_classes")
        _need(isinstance(self.mesh_classes, list) and bool(self.mesh_classes), "mesh_classes")
        self.uv_tiles = geometry.get("uv_tiles")
        _need(self.uv_tiles == 1, "domain.geometry.uv_tiles: a single UV tile")
        self.inputs = geometry.get("inputs", {})
        _need(isinstance(self.inputs, dict), "domain.geometry.inputs")
        self.output = document.get("output")
        _need(isinstance(self.output, dict), "domain.output")
        for key in ("resolutions", "formats", "colour_spaces", "channels"):
            _need(isinstance(self.output.get(key), list), f"domain.output.{key}")
        for usage, rule in self.inputs.items():
            _need(isinstance(rule, dict), f"domain input {usage}")
            for key in ("resolutions", "formats", "colour_spaces", "channels"):
                _need(isinstance(rule.get(key), list), f"domain input {usage}.{key}")

    def params_refusal(self, params: Mapping[str, Any]) -> Refusal | None:
        """The first parameter outside the domain, or None inside it."""
        declared = set(self.ranges) | set(self.sets)
        if missing := sorted(declared - set(params)):
            return Refusal(f"params.{missing[0]}", "missing", "every declared parameter")
        if extra := sorted(set(params) - declared):
            return Refusal(f"params.{extra[0]}", params[extra[0]], "not a parameter")
        for name, (low, high) in sorted(self.ranges.items()):
            value = params[name]
            if isinstance(value, bool):
                value = int(value)
            if not _param_number(value) or not low <= Fraction(value) <= high:
                return Refusal(f"params.{name}", value, [float(low), float(high)])
        for name, allowed in sorted(self.sets.items()):
            if not _param(params[name]) or params[name] not in allowed:
                return Refusal(f"params.{name}", params[name], allowed)
        for constraint in self.constraints:
            total = sum(
                Fraction(c) * Fraction(params[name])
                for name, c in constraint["coefficients"].items()
            )
            if total > Fraction(constraint["max"]):
                return Refusal("params", dict(params), constraint)
        return None

    @property
    def single_seed(self) -> bool:
        return self.seed_policy == "listed" and len(self.seeds) == 1
