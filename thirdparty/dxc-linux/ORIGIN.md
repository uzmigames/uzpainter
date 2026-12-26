# Origin of DXC for Linux

| Field | Value |
|---|---|
| Upstream | https://github.com/microsoft/DirectXShaderCompiler |
| Release | `v1.9.2602` |
| Tag commit | `21d28f727ad395b59394815ef76012e432f7e4e5` |
| Archive | https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.9.2602/linux_dxc_2026_02_20.x86_64.tar.gz |
| Archive SHA-256 | `a1d3e3b5e1c5685b3eb27d5e8890e41d87df45def05112a2d6f1a63a931f7d60` |
| Archive root | `./` (stripped; paths below are relative to it) |
| Retrieved | 2026-12-25 |
| Importer | Decision 442, run with `python -m tools.vendoring.import_thirdparty` for UzmiGames |
| Version source | the Linux package of the release `thirdparty/dxc/` is taken from |
| Licence | `ReleaseNotes.md` "Licenses": `LICENSE-LLVM.txt` (University of Illinois/NCSA) for all files but `d3d12shader.h`, which is not selected |
| Licence files | `LICENSE-LLVM.txt` (verbatim) |
| Distribution role | shipped: `libdxcompiler.so` beside `UzPainter`; `WinAdapter.h` build-only |
| Selected features | x86-64 library and `WinAdapter.h`, which `dxcapi.h` (`thirdparty/dxc/`) includes outside Windows; no `libdxil.so`, since SPIR-V needs no DXIL validator |
| Include directories | `thirdparty/dxc-linux/include/dxc` |

Every file below is byte-equal to the archive member at the same path; none was taken from a UzEngine tree. `MANIFEST.json` records the SHA-256 of each file.

## Licence inventory

- Status: confirmed against the pinned package (licence text, notices, hash, features, role)

## Selected files (4)

- `LICENSE-LLVM.txt` (1,936 bytes)
- `ReleaseNotes.md` (20,127 bytes)
- `include/dxc/WinAdapter.h` (29,889 bytes)
- `lib/libdxcompiler.so` (31,076,672 bytes)

## Comparison with UzEngine's copy

Selected for UzPainter's Linux build; UzEngine's tree at the commit has no copy of this package, so there is nothing to compare.
