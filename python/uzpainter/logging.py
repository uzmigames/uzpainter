"""The reference program's documented `uzpainter.logging` module: the facade over the native
`uzpainter_native` module (messages to the script's log). Documented symbols only; the
implementation is `uzpainter_facade` (`python/FACADE.md`)."""

from uzpainter_facade.logging import (
    DBG_ERROR,
    DBG_INFO,
    DBG_WARNING,
    ERROR,
    INFO,
    WARNING,
    error,
    info,
    log,
    warning,
)

__all__ = [
    "DBG_ERROR",
    "DBG_INFO",
    "DBG_WARNING",
    "ERROR",
    "INFO",
    "WARNING",
    "error",
    "info",
    "log",
    "warning",
]
