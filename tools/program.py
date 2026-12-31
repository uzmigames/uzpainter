"""The name of a built program: `UzPainter.exe` on Windows, `UzPainter` on Linux."""

from __future__ import annotations

import os

EXE = ".exe" if os.name == "nt" else ""
