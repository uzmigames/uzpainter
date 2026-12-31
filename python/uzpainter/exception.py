"""The reference program's documented `uzpainter.exception` module: the facade over the native
`uzpainter_native` module (the reference program's documented exceptions). Documented symbols only;
the implementation is `uzpainter_facade` (`python/FACADE.md`)."""

from uzpainter_native.exception import (
    ProjectError,
    ResourceNotFoundError,
    ServiceNotFoundError,
)

__all__ = [
    "ProjectError",
    "ResourceNotFoundError",
    "ServiceNotFoundError",
]
