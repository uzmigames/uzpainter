## 0. Closed on 2026-12-23, not finished (decision 440)
- 14 of 14 items were not done. Their boxes stay open below: nothing here says that they were.
- The task belongs to the plan of being equal to the reference program, which decision 439 ended. The owner ordered it archived on 2026-12-23.
- What production needs of it is `phase6_creature-bake`.

## 1. Prerequisites
- [ ] 1.1 Prerequisites accepted: phase3.3_baker-evidence-publication, phase3.2_baker-normal

## 2. Implementation
- [ ] 2.1 Implement `CurvatureMethod` `FromMesh` with `NbSecondary`, `SamplingRadius` and `MaxDistanceRelativeScale`
- [ ] 2.2 Implement `CurvatureMethod` `FromNormalMap` from the baked `Normal` map of the same request
- [ ] 2.3 Implement `AutoMinMax` bounds over the set and `TonemappingBounds`; record the effective bounds in `baked.effective_normalization` and the receipt
- [ ] 2.4 Reuse recorded effective bounds on re-bake and across a linked set when requested
- [ ] 2.5 Author the `Curvature` Tier 2b manifests under `parity/manifests/`

## 3. Tests
- [ ] 3.1 Tier 2b on plane, sphere and bevelled cube with highs for both methods: hit/coverage first, then maps, exact against private goldens
- [ ] 3.2 Tier 2b on the wand and hat low/high/cage pairs, exact against private goldens
- [ ] 3.3 Repeat 3.1 at two thread counts and on each qualified ISA; identical bytes
- [ ] 3.4 Normalisation test: effective bounds recorded; a re-bake reusing them reproduces the map; no silent auto-rescale when `AutoMinMax` is off

## 4. Acceptance
- [ ] 4.1 Acceptance: `Curvature` Tier 2b exact or covered by an owner-approved exception on every fixture; effective bounds recorded and reused

## 5. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 5.1 Update or create documentation covering the implementation
- [ ] 5.2 Write tests covering the new behavior
- [ ] 5.3 Run tests and confirm they pass

## 6. Recording requests (2026-11-02, decision 384)
- Item 3.1's reference recordings are requested: `parity/envelopes/painter-12.2.0_js-api.1.1.20-env-a981b586eae7/requests/tier2b/bakes/curvature-<scene>-{from-mesh,from-normal-map}.json` (6; the recorder now sets `set_curvature_method`). Not yet recorded; 3.2 has no request.

## 7. Shared-core comparison (2026-11-09, decision 415)
- `python -m tools.bake.usage_tier2b` bakes each admitted golden (admitted 2026-11-02, b0f751e2) from its own sequence with `bake-files` and compares the reference program's nonzero texels with the native hits and covered texels (counts only; `tests/bake/test_usage_tier2b.py`). The core before 5bcb3c03 and HEAD (decision 408 samples, `SmoothNormals`) were both run through the same driver; r1 = r2 in every golden.
- Not compared: the CPU baker does not bake Curvature, so the shared-core change does not reach these goldens. In `curvature-sphere-from-mesh`, the reference program writes a value on 262143 of 262144 texels, so a hit-set comparison would not apply anyway. No item is ticked.

## 8. Production profile (2026-12-22, decisions 433 and 434)
- A project of the production profile (`uzp-production-1`, never the default) bakes and binds this map by UzPainter's own rule, `uncertified` in its receipt. It closes no item here: they ask for the reference program's result, and an exact project keeps its refusals (decision 433 §3). No item is ticked.
- The first Curvature baker: probes on the circle of `SamplingRadius`, 0.5 flat, above it convex; `AutoMinMax` or symmetric `TonemappingBounds`, the effective bounds in the binding (`src/bake/production_maps.h`). Asymmetric bounds are refused.
- It is a rule of ours, not the reference program's `FromMesh` or `FromNormalMap` (2.1, 2.2). Reusing recorded bounds on a re-bake or across a linked set (2.4) is not implemented.
- Evidence: native cases `production_*` (`tests/bake/production_bake_cases.h`), `tests/python/test_production_bake.py`; compared with `bake.maps` of the UzmiGames Toolbox on one creature at 4096 (`src/evaluator/PRODUCTION.md` §4, 8-bit codes): mean 0.008, correlation 1.000.
