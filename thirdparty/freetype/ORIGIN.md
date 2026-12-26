# Origin of FreeType headers

| Field | Value |
|---|---|
| Upstream | https://gitlab.freedesktop.org/freetype/freetype |
| Release | `VER-2-14-2` |
| Tag commit | `f4205da14867c5387cd6a329b90ee10a6df6eeff` |
| Archive | https://download.savannah.gnu.org/releases/freetype/freetype-2.14.2.tar.xz |
| Archive SHA-256 | `4b62dcab4c920a1a860369933221814362e699e26f55792516d671e6ff55b5e1` |
| Archive root | `freetype-2.14.2/` (stripped; paths below are relative to it) |
| Retrieved | 2026-12-25 |
| Importer | Decision 442, run with `python -m tools.vendoring.import_thirdparty` for UzmiGames |
| Version source | UzPainter's selection: the newest FreeType release on the retrieval date |
| Licence | FreeType License (`docs/FTL.TXT`), chosen from the FTL/GPL-2.0 dual licence |
| Licence files | `LICENSE.TXT`, `docs/FTL.TXT` (verbatim) |
| Distribution role | build-only: the types of the labels' text (`src/platform/linux/posix_text.h`); the library is the system's, loaded when a label is drawn |
| Selected features | `freetype.h` and the headers it reaches |
| Include directories | `thirdparty/freetype/include` |

Every file below is byte-equal to the archive member at the same path; none was taken from a UzEngine tree. `MANIFEST.json` records the SHA-256 of each file.

## Licence inventory

- Status: confirmed against the pinned package (licence text, notices, hash, features, role)

## Selected files (17)

- `LICENSE.TXT` (2,149 bytes)
- `docs/FTL.TXT` (6,743 bytes)
- `include/freetype/config/ftconfig.h` (1,614 bytes)
- `include/freetype/config/ftheader.h` (23,919 bytes)
- `include/freetype/config/ftoption.h` (41,690 bytes)
- `include/freetype/config/ftstdlib.h` (4,576 bytes)
- `include/freetype/config/integer-types.h` (7,450 bytes)
- `include/freetype/config/mac-support.h` (1,645 bytes)
- `include/freetype/config/public-macros.h` (4,240 bytes)
- `include/freetype/freetype.h` (177,129 bytes)
- `include/freetype/fterrdef.h` (12,559 bytes)
- `include/freetype/fterrors.h` (9,301 bytes)
- `include/freetype/ftimage.h` (42,337 bytes)
- `include/freetype/ftmoderr.h` (6,675 bytes)
- `include/freetype/ftsystem.h` (8,502 bytes)
- `include/freetype/fttypes.h` (14,735 bytes)
- `include/ft2build.h` (990 bytes)

## Comparison with UzEngine's copy

Selected for UzPainter's Linux build; UzEngine's tree at the commit has no copy of this package, so there is nothing to compare.
