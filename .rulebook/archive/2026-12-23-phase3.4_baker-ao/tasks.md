## 0. Closed on 2026-12-23, not finished (decision 440)
- 13 of 14 items were not done. Their boxes stay open below: nothing here says that they were.
- The task belongs to the plan of being equal to the reference program, which decision 439 ended. The owner ordered it archived on 2026-12-23.
- What production needs of it is `phase6_creature-bake`.

## 1. Prerequisites
- [x] 1.1 Prerequisites accepted: phase3.3_baker-evidence-publication
  - 2026-12-22: archived on decision 437: `.rulebook/archive/2026-12-23-phase3.3_baker-evidence-publication/`.

## 2. Implementation
- [ ] 2.1 Implement the `AO` baker: secondary rays over the hemisphere per `Spread`/`Distribution`/`NbSecondary`, distance window `MinDistance`/`MaxDistance`/`MaxDistanceRelativeScale`, `IgnoreBackfaceSecondary`, `FilterMethodSecondary`
- [ ] 2.2 Implement `Attenuation`, `GroundPlane` and `GroundOffset`
- [ ] 2.3 Report AO misses from hit evidence, separated from real holes, hidden surfaces and low AO, in the receipt
- [ ] 2.4 Implement the optional wider second pass applied only to missed texels, off by default, recorded in the receipt
- [ ] 2.5 Author the `AO` Tier 2b manifests under `parity/manifests/` with the reference CPU backend recorded

## 3. Tests
- [ ] 3.1 Tier 2b on plane, sphere and bevelled cube with highs (with and without `GroundPlane`): hit/coverage first, then maps, exact against private goldens
- [ ] 3.2 Tier 2b on the wand and hat low/high/cage pairs, exact against private goldens
- [ ] 3.3 Repeat 3.1 at two thread counts and on each qualified ISA; identical bytes
- [ ] 3.4 Miss-evidence test on the buried-face fixture: misses counted apart from hidden and low-AO texels; the second pass changes only missed texels

## 4. Acceptance
- [ ] 4.1 Acceptance: `AO` Tier 2b exact or covered by an owner-approved exception on every fixture

## 5. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 5.1 Update or create documentation covering the implementation
- [ ] 5.2 Write tests covering the new behavior
- [ ] 5.3 Run tests and confirm they pass

## 6. Recording requests (2026-11-02, decision 384)
- Item 3.1's reference recordings are requested: `parity/envelopes/painter-12.2.0_js-api.1.1.20-env-a981b586eae7/requests/tier2b/bakes/ao-<scene>-{no-ground-plane,ground-plane}.json` (6). Not yet recorded; 3.2 and the buried-face golden of 3.4 have no request.

## 7. Shared-core comparison (2026-11-09, decision 415)
- `python -m tools.bake.usage_tier2b` bakes each admitted golden (admitted 2026-11-02, b0f751e2) from its own sequence with `bake-files` and compares the reference program's nonzero texels with the native hits and covered texels (counts only; `tests/bake/test_usage_tier2b.py`). The core before 5bcb3c03 and HEAD (decision 408 samples, `SmoothNormals`) were both run through the same driver; r1 = r2 in every golden.
- Coverage: plane and sphere (with and without `GroundPlane`) equal before and after (65536, 241782 hits). Bevelled cube: 2136 reference-only texels before, equal after (108192). No golden regressed.
- Maps not compared: the native baker refuses the reference program's default `Attenuation 'Linear'` and `GroundPlane` on, so the hit set comes from the same sequence baked as Normal. No item is ticked.

## 8. Production profile (2026-12-22, decisions 433 and 434)
- A project of the production profile (`uzp-production-1`, never the default) bakes and binds this map by UzPainter's own rule, `uncertified` in its receipt. It closes no item here: they ask for the reference program's result, and an exact project keeps its refusals (decision 433 §3). No item is ticked.
- Beyond the exact baker: `SubSampling`, `DilationWidth`, distances in centimetres, 1 on misses.
- Towards 2.3: the receipt counts misses and hidden texels apart (decision 347, native `accounting_buried_face`), and a production bake also draws the misses (`uzpainter.baking.misses`, `save_miss_image`). Neither tells a real hole of the high from a ray that was too short.
- 2.1 and 2.2: `Attenuation` other than None, `GroundPlane`, `Spread` other than 180 and `IgnoreBackfaceSecondary` other than Never stay refused in both kinds of profile. 2.4 is not started.
- Evidence: native cases `production_*` (`tests/bake/production_bake_cases.h`), `tests/python/test_production_bake.py`; compared with `bake.maps` of the UzmiGames Toolbox on one creature at 4096 (`src/evaluator/PRODUCTION.md` §4, 8-bit codes): mean 9.2 per texel, the noise of 64 rays from two sequences; 1.2 over blocks of 16 x 16 texels.
