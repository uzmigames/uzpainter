# Origin of Embree for Linux

| Field | Value |
|---|---|
| Upstream | https://github.com/RenderKit/embree |
| Release | `v4.4.1` |
| Tag commit | `f590db83ef6559387df7f6d8725c34fb7acf851d` |
| Archive | https://github.com/RenderKit/embree/releases/download/v4.4.1/embree-4.4.1.x86_64.linux.tar.gz |
| Archive SHA-256 | `aa506a55a581055e30cdc8819557dd4163ed514fc63ce4c1d66a6df82631be3f` |
| Archive root | `(none)` (stripped; paths below are relative to it) |
| Retrieved | 2026-12-25 |
| Importer | Decision 442, run with `python -m tools.vendoring.import_thirdparty` for UzmiGames |
| Version source | the Linux package of the release `thirdparty/embree/` is taken from |
| Licence | Apache-2.0 (`share/doc/Embree_superbuild/LICENSE.txt`); `libtbb.so.12` is oneTBB, Apache-2.0, with its notices in `third-party-programs-TBB.txt` |
| Licence files | `share/doc/Embree_superbuild/LICENSE.txt`, `share/doc/Embree_superbuild/third-party-programs.txt`, `share/doc/Embree_superbuild/third-party-programs-TBB.txt` (verbatim) |
| Distribution role | shipped: `libembree4.so.4` and `libtbb.so.12` beside `UzPainter`, loaded at run time by the bakers and the `embree` stage of `selftest` |
| Selected features | Prebuilt x86-64 libraries with TBB tasking; the headers are those of `thirdparty/embree/`, the same release |
| Include directories |  |

Every file below is byte-equal to the archive member at the same path; none was taken from a UzEngine tree. `MANIFEST.json` records the SHA-256 of each file.

## Licence inventory

- Status: confirmed against the pinned package (licence text, notices, hash, features, role)

## Selected files (5)

- `lib64/libembree4.so.4` (36,858,536 bytes)
- `lib64/libtbb.so.12` (2,444,960 bytes)
- `share/doc/Embree_superbuild/LICENSE.txt` (11,358 bytes)
- `share/doc/Embree_superbuild/third-party-programs-TBB.txt` (46,979 bytes)
- `share/doc/Embree_superbuild/third-party-programs.txt` (111,266 bytes)

## Comparison with UzEngine's copy

Selected for UzPainter's Linux build; UzEngine's tree at the commit has no copy of this package, so there is nothing to compare.
