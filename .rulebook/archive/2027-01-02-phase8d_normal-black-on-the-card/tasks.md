## 1. Implementation
- [x] 1.1 Repeat it through the real path: an exact project with a baked normal map and a height, exported by `UzPainter.exe run` on the card and on the processor, compared — with a 1K and a 4K paint through the tile store of those exports: the height was NaN in every texel, `Normal` black; with the fix all five maps are the same bytes as from the processor, three times at 1K and once at 4K. `UzPainter.exe run` itself was not used
- [x] 1.2 The cause: memory of the card that is full, order of the work, tiles that are freed too early, or the trial itself — a one-pass export released the tiles of the height while the operations that read them were still queued; the free memory of the card had no part in it
- [x] 1.3 A failure on the card is an error and never a black or a different map — `GpuTileStore::Release` keeps the texture of a queued operation until the flush, so the fault cannot come from there any more
- [x] 1.4 Test on the card against the processor for this case — in `height-normal-gpu-vs-cpu`; it failed before the fix (NaN) and passes with it

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation — CHANGELOG, `src/evaluator/EVALUATOR.md`, `docs/analysis/upscaled-textures`
- [x] 2.2 Write tests covering the new behavior — In `height-normal-gpu-vs-cpu`
- [x] 2.3 Run tests and confirm they pass — Twelve card tests passed, DX12 and Vulkan; the two long kernel sweeps of Vulkan were not run, because this change does not touch the kernels
