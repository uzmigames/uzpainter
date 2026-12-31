## 0. Closed on 2026-12-23, not finished (decision 440)
- 17 of 17 items were not done. Their boxes stay open below: nothing here says that they were.
- The task belongs to the plan of being equal to the reference program, which decision 439 ended. The owner ordered it archived on 2026-12-23.
- Production needs pictures of a painted model, not Iray's: `phase6_look-without-blender`.

## 1. Prerequisites
- [ ] 1.1 Prerequisites accepted: phase3.4_path-tracer-transport, phase3.5_path-tracer-materials

## 2. Implementation
- [ ] 2.1 Write production-profile settings sheets for Wand v1, Belt v5 and Tunic v10 (environment by hash, display configuration, cameras) and author their fixture descriptions in `parity/manifests/`; settings limited to the fixed pipeline of decision 038 (v2 common block or `ref_match`), display configuration pinned to OCIO `Default - sRGB` and shader to the `open-pbr` defaults by decision 038; Tunic v10 subject to the "Double sided" scope point of decision 042
- [ ] 2.2 Capture the production-project Iray references per `07-…` §2.2 (two session-separated captures plus one at k·S), storing blobs and panel evidence privately and hashes publicly
- [ ] 2.3 Implement the noise measurement of `07-…` §4 step 1 for every analytic and production fixture
- [ ] 2.4 Implement the comparison in the reference's own encoding with per-region statistics, mean signed Δ and standard error, 2×/4×/8× downsampled statistics and pinned FLIP (diagnostic only)
- [ ] 2.5 Produce the DXR-versus-Vulkan cross-backend report on the same fixtures
- [ ] 2.6 Draft exception proposals (domain, metrics, noise-floor-derived bounds, `uncontrolled` settings relied on) with decision drafts for the owner
- [ ] 2.7 Implement the defect-detection test: the proposed bounds MUST fail a missing channel, a wrong lobe, a roughness offset and a wrong environment rotation
- [ ] 2.8 Write the Tier 3 report under `parity/reports/phase3/` (numbers only), marking every comparison without an approved entry `blocked` and failing structural differences outright

## 3. Tests
- [ ] 3.1 Capture qualification: every production reference passes the convergence check and current-frame verification (silhouette matches the recorded camera)
- [ ] 3.2 Comparison-tool tests on authored synthetic images: exact statistics for a known offset and known noise; display-referred 8-bit path applies the same transform and quantisation as the reference
- [ ] 3.3 Defect-detection test run against every proposed bound
- [ ] 3.4 Guard test: no reference pixel, difference map or crop appears in the repository; the public report carries numbers only

## 4. Acceptance
- [ ] 4.1 Acceptance: Tier 3 report produced with noise floor, per-region statistics and cross-backend report; exception proposals submitted; unapproved comparisons reported `blocked`

## 5. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 5.1 Update or create documentation covering the implementation
- [ ] 5.2 Write tests covering the new behavior
- [ ] 5.3 Run tests and confirm they pass

## 6. Recording requests (2026-11-02, decision 385)
- The 32 stale analytic Tier 3 references are re-requested under the current envelope (`parity/envelopes/painter-12.2.0_js-api.1.1.20-env-a981b586eae7/requests/phase0/` and `tier3/`). Not yet recorded; the production references still have none.
