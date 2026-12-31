## 0. Closed on 2026-12-23, not finished (decision 440)
- 10 of 14 items were not done. Their boxes stay open below: nothing here says that they were.
- The task belongs to the plan of being equal to the reference program, which decision 439 ended. The owner ordered it archived on 2026-12-23.
- What production needs of it is `phase6_uzengine-check`.

## 1. Prerequisites
- [x] 1.1 Prerequisites accepted: `phase2.10_pilot-tunic-recovery`
  - 2026-12-22: archived with no open item: `.rulebook/archive/2026-11-05-phase2.10_pilot-tunic-recovery/`.

## 2. Children (mandatory, in dependency order)
- [x] 2.1 Child accepted: `phase3.1_uze-uztexture-writer`. Accepted and archived 2026-10-21 (decision 343). Its deterministic BC encoders and mips, layout-correct `.uztexture` (read back through the test reader), negative-Z normal guard and lossy-derivative report are evidenced by its items 3.1 to 3.7, and the green full suite at `1103f00c`. The equality items of this task, such as 4.2, stay open here.
- [x] 2.2 Child accepted: `phase3.2_uze-uzmat-preset`. Accepted and archived 2026-11-09: the full shipped preset plans and publishes in AO_Mixed's scope (decisions 411, 418, 419) with every derivative beside its canonical map, the `.uzmat` binding the generation's derivatives, and a black emissive synthesized for stacks without an Emissive channel (decision 420). On wand v1 the dry run lists exactly the table's files, and the canonical maps equal the same rebuild's proven PNG route on every texel (its notes, section 10). Items 3.1 (belt v5, tunic v10), 3.2 and 4.2 stay open here.
- [ ] 2.3 Child accepted: `phase3.3_uze-consumer-fixture`
- [x] 2.4 Child accepted: `phase3.3_uze-png-cook-cli` (decision 380; prerequisite in `docs/task-index.md`). Accepted and archived 2026-11-10: `UzPainter.exe cook-uzengine` cooks 8/16-bit PNG sets into the preset's `.uztexture` set and `.uzmat` through the preset's own cook (`CookUzEngineDerivative`, `WriteUzEngineMaterial`); a native export's canonical maps cook to its own bytes, equal decoded inputs give equal bytes, every refusal writes nothing (`tests/export/test_uze_png_cook.py`, 29 passed on `0f0ce487`). That UzEngine loads the files stays with 2.3

## 3. Integration
- [ ] 3.1 Run the UzEngine preset end to end on wand v1, belt v5 and tunic v10 through the export plan compiler and generational publication (`08-export.md` §5)
- [ ] 3.2 Consolidate the per-asset consumer gaps (SpecularWeight, SM5 opacity route, any binding the fixture rejects) into one gap report in `parity/reports/phase3/`
- [ ] 3.3 Regenerate the capability manifest with the UzEngine preset and its outputs at their proven status

## 4. Tests
- [ ] 4.1 Consumer-matrix row 9 (`08-export.md` §5.1) passes on wand v1 through the fixture of `phase3.3_uze-consumer-fixture`
- [ ] 4.2 Same build, project and config yield byte-identical `.uzmat`, `.uztexture` and canonical maps across two runs (EXP-05)

## 5. Acceptance
- [ ] 5.1 DAG gate P3-UZE met: the preset loads and renders in the external UzEngine fixture; gaps listed

## 6. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 6.1 Update or create documentation covering the implementation
- [ ] 6.2 Write tests covering the new behavior
- [ ] 6.3 Run tests and confirm they pass
