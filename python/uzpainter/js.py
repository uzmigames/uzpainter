"""The reference program's documented `uzpainter.js` module: the facade over the native
`uzpainter_native` module (10 §3: the alg.* whitelist). Documented symbols only; the implementation
is `uzpainter_facade` (`python/FACADE.md`)."""

from uzpainter_facade.js import (
    evaluate,
)

__all__ = [
    "evaluate",
]
