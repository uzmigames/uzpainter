"""The reference program's documented `uzpainter.properties` module: the facade over the native
`uzpainter_native` module (parameters: the keys of the bake parameters). Documented symbols only;
the implementation is `uzpainter_facade` (`python/FACADE.md`)."""

from uzpainter_native.properties import (
    Property,
)

__all__ = [
    "Property",
]
