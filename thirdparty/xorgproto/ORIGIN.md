# Origin of xorgproto headers

| Field | Value |
|---|---|
| Upstream | https://gitlab.freedesktop.org/xorg/proto/xorgproto |
| Release | `xorgproto-2025.1` |
| Tag commit | `c18d2bc22813793bba7f0e4e603c0104d7724802` |
| Archive | https://www.x.org/releases/individual/proto/xorgproto-2025.1.tar.xz |
| Archive SHA-256 | `56898c716c0578df8a2d828c9c3e5c528277705c0484381a81960fe1a67668e8` |
| Archive root | `xorgproto-2025.1/` (stripped; paths below are relative to it) |
| Retrieved | 2026-12-25 |
| Importer | Decision 442, run with `python -m tools.vendoring.import_thirdparty` for UzmiGames |
| Version source | UzPainter's selection: the newest xorgproto release on the retrieval date |
| Licence | MIT and X11-style licences (`COPYING-x11proto`; `COPYING-kbproto` for `XKB*.h`) |
| Licence files | `COPYING-kbproto`, `COPYING-x11proto` (verbatim) |
| Distribution role | build-only: the protocol headers those of `thirdparty/x11/` include |
| Selected features | The headers reached from `src/platform/linux/` only |
| Include directories | `thirdparty/xorgproto/include` |

Every file below is byte-equal to the archive member at the same path; none was taken from a UzEngine tree. `MANIFEST.json` records the SHA-256 of each file.

## Licence inventory

- Status: confirmed against the pinned package (licence text, notices, hash, features, role)

## Selected files (10)

- `COPYING-kbproto` (1,164 bytes)
- `COPYING-x11proto` (5,256 bytes)
- `include/X11/X.h` (20,137 bytes)
- `include/X11/Xatom.h` (2,518 bytes)
- `include/X11/Xfuncproto.h` (7,946 bytes)
- `include/X11/Xosdefs.h` (3,115 bytes)
- `include/X11/extensions/XKB.h` (28,212 bytes)
- `include/X11/extensions/XKBstr.h` (19,697 bytes)
- `include/X11/keysym.h` (2,769 bytes)
- `include/X11/keysymdef.h` (186,629 bytes)

## Comparison with UzEngine's copy

Selected for UzPainter's Linux build; UzEngine's tree at the commit has no copy of this package, so there is nothing to compare.
