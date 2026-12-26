# 442. UzPainter also builds for Linux x64 from the same sources, with Vulkan as its backend

**Status**: proposed
**Date**: 2026-12-25
**Related Tasks**: none

## Context

Decision 022 keeps UzPainter on Windows 10/11 x64 and lists Linux as rejected for then. A user of the pipeline works on Linux, with an AMD card, and needs the program there with the results and the speed it has on Windows. The code is close to it already: the build is `zig build`, the second backend is Vulkan (decision 313, `phase3.2_vulkan-ray-tracing`), and the vendored core keeps UzEngine's Linux branches of its Vulkan files.

## Decision

1. **One tree, one recipe.** `zig build painter` builds for the host, Windows or Linux x64. A file that needs the system holds both forms, under `#ifdef _WIN32`; there is no second tree and no layer that imitates Windows. Four sources of the core exist only for Windows (`platform/windows/`); their Linux form is `src/platform/linux/`, against the same headers.
2. **The backend.** Linux has no DirectX: `render::kDefaultBackend` is Vulkan there, `selftest` skips the DX12 stages, and `--gpu-backend dx12` answers as a machine without DX12 does. AMD and NVIDIA use their own Vulkan driver. DXC's `-Gis` marks the arithmetic of a kernel exact but not its conversions, and Mesa's drivers then skip the rounding of a double that becomes a float32 and a double again; on Linux the kernel cache marks every conversion too (`MarkConversionsExact`, `src/render/kernel_cache.cpp`), which the kernels need to give the bytes of their CPU references.
3. **The processor in place of the card.** `UZP_VULKAN_SOFTWARE=1` selects the driver that runs on the processor (Mesa's lavapipe), and only that one; the bake then uses Embree, as with DX12 absent on Windows. It is never chosen on its own: without a card and without the variable the error is `gpu_backend_unavailable`.
4. **The bake casts its rays on Vulkan** where the device has ray queries, as it does with DXR 1.1 on Windows. On Windows the choice stays as it was. There an AO hit nearer than 2^-20 of the origin's largest coordinate does not count; on Vulkan one nearer than 2^-15 of the size of the triangle the ray leaves does not count either, because an AMD card places the hits of a flat ray in a large triangle that far off.
5. **AVX2 by function.** The sparse solver of the unwrap and the row flood of the padding have an AVX2 form, chosen at run time, with the results of the plain one. The rest of the program keeps the baseline instruction set, because the block encoder's result changes with it.
6. **The interpreter and the libraries** lie beside the executable, as on Windows: CPython 3.13, DXC, Embree and TBB for Linux, found through the run path `$ORIGIN`, the only one the check of decision 394 now takes. X11 and FreeType are the system's, loaded when a window or a label first needs them.
7. **The worker** talks over a Unix socket that only its user can open, stops with SIGTERM where Windows has CTRL_BREAK, and writes `crash.txt` and `crash.json` where Windows writes a minidump.

## Evidence

There was no Windows machine and no NVIDIA card: "original" is the program of the commit before, cross-compiled and run under Wine, and the card is an AMD RX 9060 XT with Mesa's driver.

- **Windows is not changed.** The modified program, cross-compiled, gives under Wine the bytes of the original for every command that Wine can run: the unwrap, the seven maps of a bake on the processor, a paint, its maps, exports and review. The MCP tool list is the same, 73 tools. DX12 does not start under Wine, so its paths were only compiled; of the shaders only `bake_rays.hlsl` changed, and its DXIL is the same byte for byte in both entry points.
- **Linux against the original, on one character.** The maps, exports, bundles, ID maps and transfers are the same files. Two differ: the text of the review sheet, which FreeType draws, and the last decimal of some coordinates of the unwrap, whose picture is the same.
- **The card against the processor.** Six of the seven maps of the character are the same or differ by one 8-bit step; the AO differs by more than two steps in 0.003 % of the texels. `tests/python/test_bake_on_card.py` passes; without the rule of point 4 its AO was darker in 4 % of the texels, by up to 40 steps.
- **AVX2 on and off** gives the same bytes for the unwrap and for a paint.
- **Time on Linux**, the least of three runs on a machine in use, four threads each: unwrap 31.6 s, bake at 1024 3.9 s on the card or 7.8 s on the processor, paint 5.7 s, export 1.5 s.

## Alternatives Considered

- **Run the Windows program under Wine.** Rejected: DX12 goes through a translation layer, and the Python tools and the pipes behave differently.
- **A folder of Linux files and patches over the sources.** Rejected: it was the first form of this work. Every upstream change broke patches, and nobody who edits a file sees that it has a second form.
- **AVX2 for the whole program on Linux.** Rejected: the encoder of `uze` textures gives other bytes with it.
- **Memory pages of 2 MB.** Rejected: measured without a gain in the unwrap, and slower in the paint.

## Consequences

- Every change of a file with two forms has two forms to keep. The Linux build is not in the CI: no hosted check notices when one of them breaks.
- `docs/architecture/13-engine-integration.md` §5 and the README name Linux x64 as a second platform if this is accepted; decision 022 stays in force for macOS, the distribution and the CI.
- Messages keep the name `UzPainter.exe` on both systems.
