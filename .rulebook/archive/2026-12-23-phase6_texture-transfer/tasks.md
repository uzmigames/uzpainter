## 1. Implementation
- [x] 1.1 Transfer of colour and data maps between two meshes in the same place, with a search distance in centimetres and a coverage report
- [x] 1.2 Normal maps turned from the tangent frame of the source to that of the target
- [x] 1.3 The same mesh and UV gives the same maps back; a second UV of the same mesh gives them within one code outside the seams
  - Note (2026-12-23): the accepted Tick on its own mesh and UV: 2,042,221 texels equal bit for bit in the four maps. Another UV within one code outside the seams: `tests/surface/test_transfer.py`.
- [x] 1.4 One accepted creature's maps moved to one of its LODs
  - Note (2026-12-23): the accepted Tick, LOD0 to LOD2 with a new UV: every texel covered, 17 of 17 pieces paired, median distance 0.044 cm. Rendered, it differs from LOD0 by 3.1 codes on the body and 5.4 on the head, less than the LOD2 as shipped (6.2 and 6.9).

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
