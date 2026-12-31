## 0. Closed on 2026-12-23, not finished (decision 440)
- 10 of 12 items were not done. Their boxes stay open below: nothing here says that they were.
- The task belongs to the plan of being equal to the reference program, which decision 439 ended. The owner ordered it archived on 2026-12-23.
- What production needs of it is `phase6_creature-bake`.

## 1. Prerequisites
- [x] 1.1 Prerequisites accepted: phase3.3_baker-evidence-publication
  - 2026-12-22: archived on decision 437: `.rulebook/archive/2026-12-23-phase3.3_baker-evidence-publication/`.

## 2. Implementation
- [ ] 2.1 Implement the `ID` baker for each `ColorSource`: Vertex Color, Material Color, File ID, Mesh ID/Polygroup
- [ ] 2.2 Implement each `ColorGenerator` (Random, Hue shift, Grayscale) matching the reference program's assignment; record the effective palette in the receipt
- [x] 2.3 Add exact label-equality and edge-coverage diagnostics to the comparison tool
  - Note (2026-10-21): `tools/parity/tier1/compare.py` `exact_check`: for the maps a `Subject` names in `id_maps`, the equality report's map entry carries `exact_checks` [{check: `id_labels`, equal, differing_count, edge_coverage_differing_count}] (schema `parity/schema/comparison-report.json`): a texel's label is all its channels; the edge-coverage count is the differing texels on an edge of the oracle's map (a texel differing from one of its four neighbours, no wrapping); a NaN equals only a NaN. The counts reach the register as `id_label_differing_count` and `edge_coverage_differing_count` (CONTRACT.md §8.2). Evidence: `tests/parity/tier1/test_tier1_compare.py` (equal maps pass with zero counts; one edge texel off fails with differing 1 / edge 1, an added interior texel gives 2 / 1; register bounds on the counts pass one edge texel and fail the interior one; NaN and shape refusals), 34 passed, exit 0 (log `tmp/scratch/parity-tools/pytest-compare.log`). CPU only.
- [ ] 2.4 Author the `ID` Tier 2b manifests under `parity/manifests/`

## 3. Tests
- [ ] 3.1 Tier 2b on plane, sphere and bevelled cube with highs for each `ColorSource` × `ColorGenerator` pair the fixtures exercise: hit/coverage first, then maps, exact
- [ ] 3.2 Tier 2b on the wand and hat low/high/cage pairs, exact against private goldens
- [ ] 3.3 Repeat 3.1 at two thread counts and on each qualified ISA; identical bytes

## 4. Acceptance
- [ ] 4.1 Acceptance: `ID` Tier 2b exact or covered by an owner-approved exception on every fixture

## 5. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 5.1 Update or create documentation covering the implementation
- [ ] 5.2 Write tests covering the new behavior
- [ ] 5.3 Run tests and confirm they pass

## 6. Native CPU label map (2026-10-20, decision 337)
- `src/bake/id_baker.{h,cpp}` on the shared primary hit of `embree_baker.cpp`: with `ColorSource` Mesh ID / Polygroup, a hit texel's label is the index of the high mesh it hit plus one, in request order (`LowAsHigh`: the low part); 0 on non-hit texels, which keep their class. `BakeResult::id_labels` (uint16) and `id_label_meshes` (names in label order); the canonical bytes gain an `IDM1` block only when the map exists.
- Refused before any work with `NotYetSupported` naming this task: `ColorSource` Vertex color, Material color (the reference program's default) and File ID (the bake mesh carries no such input) and Submesh (unrecorded); every `ColorGenerator` (the colour the reference program gives a label is not recorded), so no colour map and no palette exist yet; `SubSampling` > 1 and `DilationWidth` > 0. A request without a generator bakes the label map only; `RequestFromParameters` always sets one.
- Parameters: ID's values are stored per texture set, saved in `bake_settings.per_baker.ID`, loaded and mapped; no link group (refused, naming this task).
- Evidence (not ticking 2.1, which needs every ColorSource): native cases `id_plane` (two high planes, one label each, 512 texels each), `id_sphere` (the sphere on the ground as one part and as two), `id_bevel` (cube and knob highs matched by name against the analytic hits; the decoy never labelled; with Always the decoy's back faces leave no label), `id_isolation`, `id_refusals`, `id_parameters`.
- Thread counts: `id_threads_in_process` and `test_bytes_equal_across_thread_counts[id-32]`: identical bytes at 1, 4 and N threads on the one qualified ISA (AVX2). Not 3.3, which repeats 3.1's Tier 2b comparison.
- Run: `python -m pytest tests/bake/test_bake_feasibility.py tests/bake/test_baking_project.py -k "id_ or id- or capability_errors or parameters or bake_settings or linked_groups or roundtrip or transactions or invalid"`, 17 passed, exit 0 (log `tmp/scratch/bakers-simple/pytest-id.log`). CPU only.
- Still open: 1.1 (prerequisites not accepted); 2.1 (only Mesh ID / Polygroup; the other sources need bake-mesh inputs and goldens); 2.2 (generators and the recorded palette wait on goldens); 2.4 (manifests); 3.1-3.3 and 4.1 (Tier 2b); the task-wide tails 5.1-5.3. No parity is claimed.

## 7. Recording requests (2026-11-02, decision 384)
- Item 3.1's reference recordings are requested for ColorSource Mesh ID / Polygroup: `parity/envelopes/painter-12.2.0_js-api.1.1.20-env-a981b586eae7/requests/tier2b/bakes/id-<scene>-mesh-id-<generator>.json` (9). Other sources and 3.2 have no request (`docs/analysis/reference-recording-backlog/03-bake-and-iray-requests.md` §3).

## 8. Shared-core comparison (2026-11-09, decision 415)
- `python -m tools.bake.usage_tier2b` bakes each admitted golden (admitted 2026-11-02, b0f751e2) from its own sequence with `bake-files` and compares the reference program's nonzero texels with the native hits and covered texels (counts only; `tests/bake/test_usage_tier2b.py`). The core before 5bcb3c03 and HEAD (decision 408 samples, `SmoothNormals`) were both run through the same driver; r1 = r2 in every golden.
- Coverage: plane and sphere equal before and after for every generator (65536, 241782 hits). Bevelled cube: 2136 reference-only texels before, equal after (108192). No golden regressed.
- Maps not compared: every recorded `ColorGenerator` (Grayscale, Hue shift, Random) is refused, and so is the default `ColorSource 'Material color'`, so the label partition is not scored. No item is ticked.

## 9. Production profile (2026-12-22, decisions 433 and 434)
- A project of the production profile (`uzp-production-1`, never the default) bakes and binds this map by UzPainter's own rule, `uncertified` in its receipt. It closes no item here: they ask for the reference program's result, and an exact project keeps its refusals (decision 433 §3). No item is ticked.
- `ColorSource` Material color writes the diffuse colour of the high material, read from FBX only; no `ColorGenerator` runs. With `DilationWidth` the gutter is a mean of its neighbours, so it can hold a colour no material has.
- Open in 2.1 and 2.2 in both kinds of profile: Vertex color, File ID, Submesh, and the reference program's palette for every generator.
- Evidence: native cases `production_*` (`tests/bake/production_bake_cases.h`), `tests/python/test_production_bake.py`; compared with `bake.maps` of the UzmiGames Toolbox on one creature at 4096 (`src/evaluator/PRODUCTION.md` §4, 8-bit codes): the regions agree on 99.999 % of the texels; the palettes differ by design.
