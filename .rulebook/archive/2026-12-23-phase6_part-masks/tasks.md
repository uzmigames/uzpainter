## 1. Implementation
- [x] 1.1 Along: 0 at the open rim or the root of each part, 1 at its tip, measured on the part's surface
- [x] 1.2 Near: distance to other named parts or ID colours, in centimetres, with a soft range
- [x] 1.3 Rim: distance to the open edge or the crease of each part, in centimetres
- [x] 1.4 Noise in 3D with its cell size in centimetres, stretched along the part when asked
  - Note (2026-12-23): `tests/surface/test_masks.py` (21 tests), format in `src/surface/SURFACE.md`.
- [x] 1.5 Compared with the masks one accepted creature computed with its own script
  - Note (2026-12-23): against the masks the accepted Coilmaw computed with its own script: correlation 0.99 along the parts, 0.96 at the gum line, 0.92 on the worn edges. The script measures to points sampled on the surface, so its distances are off by 0.13 to 0.16 cm on average; these are measured to the triangles.

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
