## 1. Implementation
- [x] 1.1 Time and peak memory by stage on one accepted creature at 4096
  - Note (2026-12-23): Abyssal Cinder Tick, 62 layers, five maps, no stored result, `python -m tools.profile_process` (new): 242 s and 32 GB before; the time was in the image sampling, the padding and the encoders on one thread, the memory in the tiles the cache kept.
- [x] 1.2 Lower peak memory, the exported bytes unchanged
  - Note (2026-12-23): 9 GB. The export reads each channel once, so the cache keeps only the masks the files share (`TileCache::SetOnePass`), and released tile buffers are used again. The five files have the same bytes.
- [x] 1.3 Shorter time, the exported bytes unchanged
  - Note (2026-12-23): 73 to 85 s. One pool of threads (`src/evaluator/parallel.h`) also runs the padding, the read-outs and the encoders; a file is encoded while the next is evaluated. Same bytes, on the original and on the green variant (76 s).
- [x] 1.4 One export at 8192 measured
  - Note (2026-12-23): 226 s and 22 GB; 2048 in 53 s and 11 GB. It needed a rule: a production project is evaluated at the size of the file, with its mesh maps resampled (`src/evaluator/PRODUCTION.md` section 2).

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
  - Note (2026-12-23): `src/evaluator/PRODUCTION.md` (what an export costs, any size), `src/evaluator/EVALUATOR.md`, `src/export/EXPORT.md`, `docs/architecture/08-export.md`, fragment `.rulebook/changes/faster-export.md`.
- [x] 2.2 Write tests covering the new behavior
  - Note (2026-12-23): `test_a_paint_exports_at_any_size`, the one-pass cache in `tests/evaluator`, the encoders on every published file, `tests/toolchain/test_profile_process.py`.
- [x] 2.3 Run tests and confirm they pass
  - Note (2026-12-23): the export, evaluator and production tests this change touches pass; 3819 of 3819 published files encode again byte for byte. Some runs had failed with a false "out of memory": MyClean, the resource governor of this machine, caps the memory of a pytest tree when the processor is above 90 % (`myclean governor`: "tightened to CPU 50 %, commit 3424 MiB"). The same nodes pass when it does not.
