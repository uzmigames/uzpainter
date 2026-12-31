## 0. Closed on 2026-12-23, not finished (decision 440)
- 10 of 14 items were not done. Their boxes stay open below: nothing here says that they were.
- The task belongs to the plan of being equal to the reference program, which decision 439 ended. The owner ordered it archived on 2026-12-23.
- What production needs of it is `phase6_relief-and-cavity-masks`.

## 1. Prerequisites
- [ ] 1.1 Prerequisites accepted: phase3.3_procedural-families

## 2. Implementation
- [x] 2.1 Implement `insert_smart_mask`: detached expansion into a mask-stack effect list attached in one transaction, `preset_ref {asset@version}` recorded, insertion outside a mask stack rejected
  - Note (2026-12-23): `insert_smart_preset` on a mask stack: the effects of a folder, one transaction, `preset_ref`, refused elsewhere (decision 438, tests/python/test_smart_preset.py).
- [ ] 2.2 Author the UzmiGames smart-mask recipes for the edge-wear, cavity-dirt, edge-crack, ground-dirt, dust and occlusion roles in the documented layer/effect model, with per-recipe provenance records
- [ ] 2.3 Register the reference smart-mask names as internal aliases resolving to the private observed structure on the owner's machine, else `UnsupportedProcedural{reason: "private preset unavailable"}`
- [x] 2.4 Extend the repository guard to reject observed preset trees, parameter collections and serialized readbacks
  - Note (2026-10-21): rule `observed-structure` in `tools/parity/guard/guard.py` (`parity/GUARD.md` §1) rejects, at any path and in ZIP members, JSON holding the recorder's shapes of observed reference data: a layer-stack node (`name` with a documented `layerstack.NodeType` as `node_type` or `type`: preset trees, `get_root_layer_nodes`, `content_effects`, `mask_effects`), a property read (`value` with `widget_type`: `get_properties`), a graph source read (`substance_properties`, or `resource_url` with `properties`/`presets`/`image_inputs`/`image_outputs`: `get_source`), levels parameters (`class` of the documented `uzpainter.levels`: `get_parameters`); a recorded blob is also rejected by its hash in the store index (`store-hash`). Tests: `test_an_observed_preset_structure_is_blocked_by_its_content` (six shapes x two paths), `test_a_recorded_preset_readback_is_blocked_and_an_authored_recipe_passes`. Evidence: `tests/parity/test_guard.py`, 118 passed, exit 0 (log `tmp/scratch/parity-tools/pytest-guard.log`); `python -m tools.parity.guard` on the whole tree with the owner's store index: 4185 files checked, 0 blocked, exit 0 (log `tmp/scratch/parity-tools/guard-repo.log`). CPU only.
- [ ] 2.5 Author the Tier 2a manifests per recipe under `parity/manifests/`, with reference rebuild instructions using only the documented API

## 3. Tests
- [ ] 3.1 Tier 2a: each recipe rebuilt in the reference program through the documented API and in UzPainter on unit sphere, bevelled cube and hat v6 low × {1024, 2048, 4096} produces equal outputs
- [x] 3.2 Insertion-rule test: `insert_smart_mask` into a content stack raises; a failing expansion attaches nothing
  - Note (2026-12-23): tests/python/test_smart_preset.py and `test_a_smart_mask_goes_into_another_layer`.
- [ ] 3.3 Alias tests: with the private structure present the alias resolves to it; without it `UnsupportedProcedural` is raised and no UzmiGames recipe is substituted
- [x] 3.4 Guard test: a recorded preset readback JSON is rejected; an authored recipe JSON passes
  - Note (2026-10-21): `test_a_recorded_preset_readback_is_blocked_and_an_authored_recipe_passes`: a stand-in smart-mask tree readback recorded into a temporary store is blocked by `store-hash` and `observed-structure`; an authored recipe JSON (lower-case `kind` nodes, UzmiGames provenance) passes. The shipped recipes of 2.2 do not exist yet; the test uses a recipe-shaped stand-in. Evidence: `tests/parity/test_guard.py`, 118 passed, exit 0 (log `tmp/scratch/parity-tools/pytest-guard.log`); `python -m tools.parity.guard` on the whole tree with the owner's store index: 4185 files checked, 0 blocked, exit 0 (log `tmp/scratch/parity-tools/guard-repo.log`). CPU only.

## 4. Acceptance
- [ ] 4.1 Acceptance: every shipped smart-mask recipe passes Tier 2a (equal or owner-approved exception); insertion, alias and guard tests pass

## 5. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 5.1 Update or create documentation covering the implementation
- [ ] 5.2 Write tests covering the new behavior
- [ ] 5.3 Run tests and confirm they pass

## 6. Production profile (2026-12-22, decision 433)
- A project of the production profile (`uzp-production-1`, never the default) paints four smart masks by UzPainter's own rule, `uncertified` in its receipt. It closes no item here: they ask for the reference program's result, and an exact project keeps its refusals (decision 433 §3). No item is ticked.
- `insert_smart_mask` takes `Dirt Cavities`, `Edges Uber`, `Occlusion Strong` and `Water Drips` and inserts one own effect over the AO and Curvature maps. That is not 2.1 and 2.2: there is no detached expansion into editable effects, no `preset_ref`, no provenance record per recipe, and no edge-crack, ground-dirt or dust role.
- Evidence: `test_a_smart_mask_name_paints_the_own_mask` (four names).
