# Origin of libX11 headers

| Field | Value |
|---|---|
| Upstream | https://gitlab.freedesktop.org/xorg/lib/libx11 |
| Release | `libX11-1.8.13` |
| Tag commit | `6c75545a1deb51f5903992c52af6bc35cc9bc103` |
| Archive | https://www.x.org/releases/individual/lib/libX11-1.8.13.tar.xz |
| Archive SHA-256 | `69606f485c2c07c14ef64f75b7bb326d48587af33795d9ab3e607c0b5f94f11c` |
| Archive root | `libX11-1.8.13/` (stripped; paths below are relative to it) |
| Retrieved | 2026-12-25 |
| Importer | Decision 442, run with `python -m tools.vendoring.import_thirdparty` for UzmiGames |
| Version source | UzPainter's selection: the newest libX11 release on the retrieval date |
| Licence | MIT and X11-style licences of its contributors (`COPYING`) |
| Licence files | `COPYING` (verbatim) |
| Distribution role | build-only: the types of the preview window (`src/platform/linux/`); the library is the system's, loaded when a window opens |
| Selected features | The three headers the window includes |
| Include directories | `thirdparty/x11/include` |

Every file below is byte-equal to the archive member at the same path; none was taken from a UzEngine tree. `MANIFEST.json` records the SHA-256 of each file.

## Licence inventory

- Status: confirmed against the pinned package (licence text, notices, hash, features, role)

## Selected files (4)

- `COPYING` (45,013 bytes)
- `include/X11/XKBlib.h` (30,994 bytes)
- `include/X11/Xlib.h` (99,801 bytes)
- `include/X11/Xutil.h` (21,355 bytes)

## Comparison with UzEngine's copy

Selected for UzPainter's Linux build; UzEngine's tree at the commit has no copy of this package, so there is nothing to compare.
