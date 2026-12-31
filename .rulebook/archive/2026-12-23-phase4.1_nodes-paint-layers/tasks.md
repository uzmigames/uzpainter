## 0. Closed on 2026-12-23, not finished (decision 440)
- 16 of 21 items were not done. Their boxes stay open below: nothing here says that they were.
- The task belongs to the plan of being equal to the reference program, which decision 439 ended. The owner ordered it archived on 2026-12-23.
- Nothing production does today needs the rest of it.

## 1. Prerequisites
- [ ] 1.1 Prerequisites accepted: `phase2.10_pilot-tunic-recovery` (parent input), `phase3.4_smart-projections`; `phase1.8_project-store`, `phase1.14_compositor-core` and `phase2.8_mcp-server` delivered

## 2. Implementation
- [x] 2.1 `paint` layer and `paint` effect kinds with the documented insertion rules (effects mono-channel in mask stacks) and the documented facade symbols for creating them
- [x] 2.2 Whole-bitmap operation writing a resource into the plane of each addressed channel at the plane's resolution and format, as one transaction creating a new copy-on-write plane version
- [ ] 2.3 Projected-bitmap operation rasterising a bitmap through every supported projection mode into the plane; unsupported modes raise `NotYetSupported` before mutation
- [ ] 2.4 Evaluation of paint content with per-channel blending, masks and content effects; empty planes read as the empty value (empty paint layers done, decision 348: transparent; plane content and content effects on paint still refused)
- [ ] 2.5 Record the Tier 0 paint goldens through the UzmiGames recorder (twice; blobs private, hashes in `parity/manifests/`); a case the reference program's documented routes cannot produce is recorded `not_migratable` with the reason
- [ ] 2.6 Migration route: paint content exported through the reference program's documented export API imported with the whole-bitmap operation, with an equality check on the migrated output
- [ ] 2.7 Native `uzpainter` paint-content operations and the typed MCP tool `paint_set`; recipe-dump entries for planes and content versions; capability-manifest and operation-matrix entries
- [x] 2.8 (decision 105, from phase1.19) `project.create` puts the reference program's empty paint layer "Layer 1" at the bottom of every new stack (recorded in both recordings of `tier0/api-probes/fill-layer-readback`); then drop its exclusion from `tests/python/test_pyapi_tier0.py`

## 3. Tests
- [ ] 3.1 Tier 0 goldens: empty paint layer and empty paint effect in content and mask stacks, exact
- [ ] 3.2 Tier 0 goldens: whole bitmaps in a paint layer and in a paint effect (content and mask stacks), exact
- [ ] 3.3 Tier 0 goldens: projected bitmaps for each supported projection mode, exact
- [ ] 3.4 Tier 0 goldens: blend modes, opacity, masks and filter effects over paint content, exact
- [x] 3.5 Store test: two paint layers on one channel and tile keep separate planes through save, reopen, revert and compaction
- [ ] 3.6 Migration test: a paint layer of an authored reference fixture exported through the documented API and re-imported reproduces the same exported maps
- [x] 3.7 API surface test: no stroke symbol in `uzpainter`, the facade or the MCP tool list
- [ ] 3.8 Python-disabled MCP conformance fixture for `paint_set` with a whole and a projected bitmap

## 4. Acceptance
- [ ] 4.1 Child acceptance met and reported to `phase4.2_remaining-nodes`: paint Tier 0 goldens exact or excepted, `not_migratable` cases reported, manifest updated

## 5. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 5.1 Update or create documentation covering the implementation
- [ ] 5.2 Write tests covering the new behavior
- [ ] 5.3 Run tests and confirm they pass
