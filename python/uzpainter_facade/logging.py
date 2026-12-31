"""`uzpainter.logging`: messages to the script's log over the native `uzpainter_native.logging`
(10 §4; `python/FACADE.md` §9).

The six severities are members of an enumeration, not integers: the reference program reads each
back by its name (`p22b-host-application` s5-s10, both recordings; decision 297). `log` takes one of
them and writes through the native module, whose severities are integers.
"""

from __future__ import annotations

import enum

import uzpainter_native

MODULE = "uzpainter.logging"


class Severity(enum.Enum):
    """The severity of a log message."""

    INFO = uzpainter_native.logging.INFO
    WARNING = uzpainter_native.logging.WARNING
    ERROR = uzpainter_native.logging.ERROR
    DBG_INFO = uzpainter_native.logging.DBG_INFO
    DBG_WARNING = uzpainter_native.logging.DBG_WARNING
    DBG_ERROR = uzpainter_native.logging.DBG_ERROR


Severity.__module__ = MODULE

INFO = Severity.INFO
WARNING = Severity.WARNING
ERROR = Severity.ERROR
DBG_INFO = Severity.DBG_INFO
DBG_WARNING = Severity.DBG_WARNING
DBG_ERROR = Severity.DBG_ERROR


def log(severity: Severity, channel: str, message: str) -> None:
    """Log a message of `severity` on `channel`."""
    if not isinstance(severity, Severity):
        raise TypeError("the severity must be one of uzpainter.logging's severities")
    uzpainter_native.logging.log(severity.value, channel, message)


def info(message: str) -> None:
    """Log an information message."""
    uzpainter_native.logging.info(message)


def warning(message: str) -> None:
    """Log a warning message."""
    uzpainter_native.logging.warning(message)


def error(message: str) -> None:
    """Log an error message."""
    uzpainter_native.logging.error(message)
