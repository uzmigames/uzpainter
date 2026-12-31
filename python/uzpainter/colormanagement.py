"""The reference program's documented `uzpainter.colormanagement` module: the facade over the native
`uzpainter_native` module (10 §4 Colour row). Documented symbols only; the implementation is
`uzpainter_facade` (`python/FACADE.md`)."""

from uzpainter_facade.colour import (
    Color,
    DataColorSpace,
    GenericColorSpace,
    LegacyColorSpace,
    NormalColorSpace,
)

__all__ = [
    "Color",
    "DataColorSpace",
    "GenericColorSpace",
    "LegacyColorSpace",
    "NormalColorSpace",
]
