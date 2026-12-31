## 0. Closed on 2026-12-23, not finished (decision 440)
- 18 of 22 items were not done. Their boxes stay open below: nothing here says that they were.
- The task belongs to the plan of being equal to the reference program, which decision 439 ended. The owner ordered it archived on 2026-12-23.
- What production needs of it is `phase6_creature-bake`.

## 1. Prerequisites
- [x] 1.1 Prerequisites accepted: phase2.10_pilot-tunic-recovery
  - 2026-12-22: archived with no open item: `.rulebook/archive/2026-11-05-phase2.10_pilot-tunic-recovery/`.

## 2. Child tasks (mandatory)
- [x] 2.1 phase3.1_baker-request-model accepted
  - 2026-12-22: archived with no open item: `.rulebook/archive/2026-11-08-phase3.1_baker-request-model/`.
- [ ] 2.2 phase3.2_baker-normal accepted
- [x] 2.3 phase3.3_baker-evidence-publication accepted
  - 2026-12-22: archived on decision 437: `.rulebook/archive/2026-12-23-phase3.3_baker-evidence-publication/`.
- [ ] 2.4 phase3.4_baker-ao accepted
- [ ] 2.5 phase3.4_baker-world-space-normal accepted
- [ ] 2.6 phase3.4_baker-id accepted
- [ ] 2.7 phase3.4_baker-curvature accepted
- [ ] 2.8 phase3.4_baker-position accepted
- [ ] 2.9 phase3.4_baker-thickness accepted
- [ ] 2.10 phase3.4_baker-height accepted
- [ ] 2.11 phase3.4_baker-bent-normals accepted
- [ ] 2.12 phase3.4_baker-opacity accepted

## 3. Integration
- [ ] 3.1 Run the full Tier 2b suite for all ten usages on the owner's machine (analytic fixtures plane, sphere, bevelled cube with highs; wand and hat low/high/cage pairs), repeated across thread counts and ISAs, hit/coverage evidence compared first, then maps
- [ ] 3.2 Publish the Tier 2b report under `parity/reports/phase3/` (numbers and hashes only; reference CPU backend and UzPainter build hash recorded; exceptions relied on listed)
- [x] 3.3 Run the MCP native-bake cancellation fixture: `bake_start` on a synthetic project, `job_cancel` while running, terminal state `cancelled`, receipt states stopped before or after commit, no partial authoritative bake bound
  - 2026-12-22: `tests/supervisor/test_supervisor_bake.py` on `d3a6b984`, Python disabled, CPU only: 3 passed. `test_bake_start_cancelled_by_job_cancel` cancels a running `bake_start`: terminal state `cancelled`, the report says where it stopped, nothing is bound.
- [ ] 3.4 Regenerate the capability manifest with each baker usage `supported` or listed as a release gap (including the `Automatic` cage mode until established)
- [ ] 3.5 API probe: the baker selection of `BakingParameters` (`is_baker_enabled`, `set_baker_enabled`, `set_enabled_bakers`, `set_textureset_enabled`; implemented by decision 433) recorded in the reference program as set→get readback and replayed exactly

## 4. Acceptance
- [ ] 4.1 Acceptance: Tier 2b published; MCP cancellation during a native bake passes; every mandatory child accepted

## 5. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 5.1 Update or create documentation covering the implementation
- [ ] 5.2 Write tests covering the new behavior
- [ ] 5.3 Run tests and confirm they pass

## 6. Recording requests (2026-11-02, decision 384)
- Item 3.1's analytic reference goldens are requested for seven usages: 63 requests under `parity/envelopes/painter-12.2.0_js-api.1.1.20-env-a981b586eae7/requests/tier2b/bakes/` (Height, Opacity, BentNormals and the Wand/Hat pairs have none).

## 7. Production profile (2026-12-22, decisions 433 and 434)
- Normal, AO, ID, Position, WorldSpaceNormal, Curvature and Thickness bake, bind, save and export in a production project; each child task holds its own note. They are UzPainter's own rules, `uncertified` in the receipt: no child is accepted through them (decision 433 §3).
- Still refused in both kinds of profile: Height as the reference program normalises it, BentNormals, the Automatic cage, `ApplyDiffusion` and `OffsetMap`. Opacity is baked natively and not bound.
- A finished job no longer holds the project's store and maps (`src/python/jobs.cpp`), so a project can be reopened after its bake in the same process.
