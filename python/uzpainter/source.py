"""The reference program's documented `uzpainter.source` module: the facade over the native
`uzpainter_native` module (fill sources). Documented symbols only; the implementation is
`uzpainter_facade` (`python/FACADE.md`)."""

from uzpainter_facade.nodes import (
    OutputMapping,
    SourceBitmap,
    SourceMode,
    SourceReference,
    SourceSubstance,
    SourceUniformColor,
)
from uzpainter_facade.procedural import ResolutionMode, ResolutionOverride

__all__ = [
    "OutputMapping",
    "ResolutionMode",
    "ResolutionOverride",
    "SourceBitmap",
    "SourceMode",
    "SourceReference",
    "SourceSubstance",
    "SourceUniformColor",
]
