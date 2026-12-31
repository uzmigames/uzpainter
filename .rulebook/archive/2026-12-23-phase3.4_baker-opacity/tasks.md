## 0. Closed on 2026-12-23, not finished (decision 440)
- 9 of 12 items were not done. Their boxes stay open below: nothing here says that they were.
- The task belongs to the plan of being equal to the reference program, which decision 439 ended. The owner ordered it archived on 2026-12-23.
- What production needs of it is `phase6_creature-bake`.

## 1. Prerequisites
- [x] 1.1 Prerequisites accepted: phase3.3_baker-evidence-publication
  - 2026-12-22: archived on decision 437: `.rulebook/archive/2026-12-23-phase3.3_baker-evidence-publication/`.

## 2. Implementation
- [x] 2.1 Implement the `Opacity` baker: high-poly opacity at the hit, misses handled per the shared ray-cast core - native CPU map in section 6 (decision 341)
- [ ] 2.2 Encode in the channel format established by the Tier 2b goldens; record it in the receipt
- [x] 2.3 Add exact alpha-equality and edge-coverage diagnostics to the comparison tool
  - Note (2026-10-21): `tools/parity/tier1/compare.py` `exact_check`: for the maps a `Subject` names in `opacity_maps`, the equality report's map entry carries `exact_checks` [{check: `alpha`, equal, differing_count, edge_coverage_differing_count}] (schema `parity/schema/comparison-report.json`): the alpha is the last channel of a grey-alpha or RGBA map, the only channel of a grey one; the edge-coverage count is the differing texels on an edge of the oracle's map (a texel differing from one of its four neighbours, no wrapping); a NaN equals only a NaN. The counts reach the register as `alpha_differing_count` and `edge_coverage_differing_count` (CONTRACT.md §8.2). Evidence: `tests/parity/tier1/test_tier1_compare.py` (equal maps pass with zero counts; one edge texel off fails with differing 1 / edge 1, an added interior texel gives 2 / 1; register bounds on the counts pass one edge texel and fail the interior one; NaN and shape refusals), 34 passed, exit 0 (log `tmp/scratch/parity-tools/pytest-compare.log`). CPU only.
- [ ] 2.4 Author the `Opacity` Tier 2b manifests under `parity/manifests/`

## 3. Tests
- [ ] 3.1 Tier 2b on plane, sphere and bevelled cube with highs: hit/coverage first, then maps, exact against private goldens
- [ ] 3.2 Tier 2b on the wand and hat low/high/cage pairs, exact against private goldens
- [ ] 3.3 Repeat 3.1 at two thread counts and on each qualified ISA; identical bytes

## 4. Acceptance
- [ ] 4.1 Acceptance: `Opacity` Tier 2b exact or covered by an owner-approved exception on every fixture

## 5. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 5.1 Update or create documentation covering the implementation
- [ ] 5.2 Write tests covering the new behavior
- [ ] 5.3 Run tests and confirm they pass

## 6. Native CPU map (2026-10-20, decision 341)
- `src/bake/opacity_baker.{h,cpp}` on the shared primary hit of `embree_baker.cpp`: the opacity of the high surface at the hit. A bake mesh carries no transparency input, so a hit texel is 1; misses, back-face hits, hidden and uncovered texels are 0 and keep their class, as in every map of the core. `BakeResult::opacity` is float32 in [0, 1], unencoded; the canonical bytes gain an `OPA1` block only when the map exists.
- Refused before any work with `NotYetSupported` naming this task and decision 341: `SubSampling` > 1 (no recorded resolve or coverage fraction) and `DilationWidth` > 0. Opacity has no parameters (`assets/defaults/baking.json`), so nothing is stored or mapped.
- Assumption: if the reference program's Opacity reads a transparency of the high mesh (a texture's alpha, a material opacity), that input lies outside the bake mesh and outside every analytic fixture.
- Evidence for 2.1: native cases `opacity_plane` (a high plane under half the low plane: the covered left half 1, the right half centre misses at 0; a full plane: every covered texel 1), `opacity_sphere` (low as high: 1 on every straight hit, the back-face contact texels 0), `opacity_bevel` (the bevelled cube with highs against the analytic hits at max_depth 0.04 and 0.07), `opacity_isolation` (with AO: AO's bytes and classes unchanged, no `OPA1` block in an AO result) and `opacity_refusals`.
- Thread counts: `opacity_threads_in_process` and `test_bytes_equal_across_thread_counts[opacity-32]`: identical bytes at 1, 4 and N threads on the one qualified ISA (AVX2). Not 3.3, which repeats 3.1's Tier 2b comparison.
- Run: `python -m pytest tests/bake/test_bake_feasibility.py -k "opacity or capability_errors"`, 8 passed, exit 0 (log `tmp/scratch/bakers-more/pytest-opacity.log`). CPU only.
- Still open: 1.1 (prerequisites not accepted); 2.2 (the channel format waits on the goldens; nothing publishes a receipt yet, `phase3.3_baker-evidence-publication`); 2.4 (manifests under `parity/manifests/`); 3.1-3.3 and 4.1 (Tier 2b against private goldens); the task-wide tails 5.1-5.3. No parity is claimed.

## 7. Recording requests (2026-11-02, decision 384)
- No reference request: Opacity has no documented export map name (`docs/analysis/reference-recording-backlog/03-bake-and-iray-requests.md` §3).

## 8. Shared-core comparison (2026-11-09, decision 415)
- The shared core now samples texels by decision 408's rasterisation and casts `SmoothNormals` primary rays along the averaged normal. Opacity has no admitted Tier 2b golden, so nothing was compared. No item is ticked.
