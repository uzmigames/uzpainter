## 1. Implementation
- [x] 1.1 The palette file: colours, hue shifts and glow per layer name or group, checked before anything changes
  - Note (2026-12-23): `src/python/palette.cpp`, the format in `src/python/PALETTE.md`; every problem of a palette comes in one message and nothing changes.
- [x] 1.2 The command writes a new project and leaves the source's bytes as they were
  - Note (2026-12-23): `UzPainter.exe recolor`, `uzpainter.layerstack.apply_palette` and the MCP tool `apply_palette`; the SHA-256 of the source is the same before and after.
- [x] 1.3 The green Tick made again from the original's project and one palette file
  - Note (2026-12-23): the Abyssal Cinder Tick (62 layers, 4096) and one palette of 3 KB, 3 s. Mean difference to the hand-made green maps: base colour 0.73 codes of 255, emissive 0.46, ORM 0.01 (the original differs by 15.6, 8.65 and 2.24); a Blender render of both differs by 0.3 codes.

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
  - Note (2026-12-23): `PALETTE.md`, `PYAPI.md`, `SUPERVISOR.md`, `docs/architecture/10-python-api.md`, `11-mcp-server.md`, `.rulebook/changes/color-variants.md`.
- [x] 2.2 Write tests covering the new behavior
  - Note (2026-12-23): `tests/python/test_palette.py` (4), `tests/supervisor/test_typed_tools.py` (1).
- [x] 2.3 Run tests and confirm they pass
  - Note (2026-12-23): both pass, with the tool snapshot of `tests/supervisor/test_supervisor_mcp.py`; ruff and mypy clean.
