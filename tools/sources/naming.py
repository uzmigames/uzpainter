"""The naming rule: a text differs from its audited version only by the neutral names.

The analyses were audited while they named the program UzPainter was compared with and its
vendor. Those names left the documents afterwards. An audited blob stays the evidence, so the
check proves the present text from it instead of trusting a new blob: every difference must be a
row of the naming table, or a link to a listed address that became its link text. Both lists are
in `docs/licensing-and-clean-room.md` (§8 and §7), the one document that spells the names.
"""

from __future__ import annotations

import re
from collections.abc import Iterator
from dataclasses import dataclass
from pathlib import Path

from tools.sources.index import backticked, iter_tables

NAMING_PATH = "docs/licensing-and-clean-room.md"
INSTALL_ALIAS = "<reference install>"

ROOTS_RE = re.compile(r"^Names: ([^.]*)\.", re.M)
ADDRESS_RE = re.compile(r"https?://[^\s;|]+")


@dataclass(frozen=True)
class Naming:
    """The allowed changes: name -> neutral texts, and the addresses whose links may go."""

    names: dict[str, tuple[str, ...]]
    addresses: frozenset[str] = frozenset()
    problems: tuple[str, ...] = ()

    def install_folder(self) -> str | None:
        """The install folder of the reference program, the name of `INSTALL_ALIAS`."""
        return next((name for name, new in self.names.items() if INSTALL_ALIAS in new), None)

    def _changes(self, audited: str) -> dict[int, list[tuple[int, tuple[str, ...]]]]:
        """Start offset -> (end offset, texts that may stand there) of every allowed change."""
        changes: dict[int, list[tuple[int, tuple[str, ...]]]] = {}
        for name, neutral in self.names.items():
            whole_word = rf"(?<![A-Za-z0-9]){re.escape(name)}(?![A-Za-z0-9])"
            for match in re.finditer(whole_word, audited):
                changes.setdefault(match.start(), []).append((match.end(), neutral))
        for address in self.addresses:
            link = rf"(\[)[^\[\]\n]*(\]\({re.escape(address)}\))"
            for match in re.finditer(link, audited):
                for group in (1, 2):
                    changes.setdefault(match.start(group), []).append((match.end(group), ("",)))
        return changes

    def first_difference(self, audited: str, present: str) -> int | None:
        """Offset in `audited` of the first change the rule does not allow; None when none is.

        Walks both texts together. `reached` maps an offset of the audited text to the offsets of
        the present text where the texts before both are proven equal but for allowed changes;
        there can be several, because a name may have more than one neutral text.
        """
        changes = self._changes(audited)
        stops = sorted({*changes, len(audited)})
        reached: dict[int, set[int]] = {0: {0}}
        furthest = 0
        while reached:
            start = min(reached)
            stop = next(s for s in stops if s >= start)
            unchanged = audited[start:stop]
            for position in reached.pop(start):
                if not present.startswith(unchanged, position):
                    same = _common_prefix(unchanged, present, position)
                    furthest = max(furthest, start + same)
                    continue
                furthest = max(furthest, stop)
                position += len(unchanged)
                if stop == len(audited):
                    if position == len(present):
                        return None
                    continue
                reached.setdefault(stop + 1, set())
                if present.startswith(audited[stop], position):
                    reached[stop + 1].add(position + 1)
                for end, neutral in changes[stop]:
                    for text in neutral:
                        if present.startswith(text, position):
                            reached.setdefault(end, set()).add(position + len(text))
        return furthest

    def admits(self, audited: str, present: str) -> bool:
        return self.first_difference(audited, present) is None


def _common_prefix(unchanged: str, present: str, position: int) -> int:
    pairs = zip(unchanged, present[position : position + len(unchanged)], strict=False)
    return next((n for n, (a, b) in enumerate(pairs) if a != b), len(present) - position)


def _rows(text: str, heading: str) -> Iterator[dict[str, str]]:
    for h2, _, rows in iter_tables(text):
        if h2.endswith(heading):
            yield from rows


def parse_naming(text: str) -> Naming:
    declared = ROOTS_RE.search(text)
    roots = [r.lower() for r in backticked(declared.group(1))] if declared else []
    names: dict[str, tuple[str, ...]] = {}
    problems: list[str] = []
    for row in _rows(text, "Naming table"):
        audited = backticked(row.get("Audited text", ""))
        neutral = backticked(row.get("Present text", ""))
        if len(audited) != 1 or not neutral:
            problems.append(f"naming row without one audited text and a present text: {row}")
        elif not any(root in audited[0].lower() for root in roots):
            problems.append(f"naming row {audited[0]!r} holds none of the declared names")
        else:
            names[audited[0]] = neutral
    addresses = {
        address
        for row in _rows(text, "Public addresses of the consulted sources")
        for address in ADDRESS_RE.findall(row.get("Address", ""))
    }
    return Naming(names, frozenset(addresses), tuple(problems))


def load_naming(root: Path) -> Naming:
    """The rule of the repository at `root`; without the document no change is allowed."""
    path = root / NAMING_PATH
    return parse_naming(path.read_text(encoding="utf-8")) if path.is_file() else Naming({})
