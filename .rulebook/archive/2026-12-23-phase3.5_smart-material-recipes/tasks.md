## 0. Closed on 2026-12-23, not finished (decision 440)
- 11 of 19 items were not done. Their boxes stay open below: nothing here says that they were.
- The task belongs to the plan of being equal to the reference program, which decision 439 ended. The owner ordered it archived on 2026-12-23.
- Nothing production does today needs the rest of it.

## 1. Prerequisites
- [ ] 1.1 Prerequisites accepted: phase3.4_smart-mask-recipes, phase3.4_smart-projections

## 2. Implementation
- [x] 2.1 Define the smart-material recipe format in the documented layer/effect model (group, layers, effects, sources, projections, smart-mask references, parameters) with a provenance record per recipe
  - Note (2026-12-23): the folder `smart-preset.json`, schema `uzpainter/smart-preset/1` (decision 438, `src/python/smart_preset.h`).
- [ ] 2.2 Design and author the initial UzmiGames smart-material recipes under `assets/`, using only certified P3-PROC families, shipped projections and shipped smart masks; record provenance for every family and resource used
- [x] 2.3 Implement `insert_smart_material`: detached expansion to an editable group with `preset_ref {asset@version}`, attached in one transaction; insertion outside the hierarchy rejected as documented
  - Note (2026-12-23): `insert_smart_preset`, and `insert_smart_material` of the facade given a folder; one transaction, `preset_ref`, refused outside a content stack (tests/python/test_smart_preset.py). A reference resource still raises.
- [x] 2.4 Implement MCP `smart_material_insert` and `apply_smart {config_json, texture_set}` with the `painter_layer_stack.py smart` semantics; failure attaches nothing and lists what would have changed
  - Note (2026-12-23): both tools run on a worker with Python disabled (`tests/supervisor/test_typed_tools.py`).
- [x] 2.5 Implement portable smart-material folders: `smart_export {uid, kind: material, path}` (recipe, resources by content hash, provenance) and insertion from such a folder
  - Note (2026-12-23): `export_smart_preset` and `smart_export`; the same group gives the same bytes (tests/python/test_smart_preset.py).
- [ ] 2.6 Add the smart-material compatibility aliases: private observed structure on the owner's machine, otherwise `UnsupportedProcedural{reason: "private preset unavailable"}`; never a UzmiGames substitute
- [ ] 2.7 Author the Tier 2a manifests for every shipped recipe under `parity/manifests/` and record the reference program rebuilds through the documented API
- [ ] 2.8 Add shipped recipes to the capability manifest with their Tier 2a evidence

## 3. Tests
- [ ] 3.1 Tier 2a for every shipped recipe: unit sphere, bevelled cube, hat v6 low × {1024, 2048, 4096} × {defaults, each recipe's recorded set, two boundary sets} × {recorded seed, one other}, exact against the reference rebuild
- [x] 3.2 Portable folder round trip: export from one project, insert into a fresh project, identical parameters, resource hashes and exported maps
  - Note (2026-12-23): `test_a_material_goes_into_a_fresh_project_unchanged` (tests/python/test_smart_preset.py).
- [x] 3.3 Transaction test: a recipe referencing an unavailable family fails with `UnsupportedProcedural`, nothing is attached and the revision does not advance
  - Note (2026-12-23): tests/python/test_smart_preset.py: what the project does not serve raises and the revision stays.
- [ ] 3.4 Alias tests: a reference smart-material name resolves to the private structure on the owner's machine and raises `private preset unavailable` on a machine without the private store (decision 200: no hosted lane)
- [x] 3.5 Tier 0 API probes: insertion rules and readback of the expanded group (`get_root_layer_nodes`, `content_effects`, `get_source`, `get_parameters`) consistent with the recipe
  - Note (2026-12-23): tests/python/test_smart_preset.py: the readback of the inserted group equals that of the exported one. UzPainter only: no recording of the reference program is compared.
- [x] 3.6 MCP `apply_smart` fixture with Python disabled
  - Note (2026-12-23): `test_apply_smart_rebuilds_its_own_layers`.

## 4. Acceptance
- [ ] 4.1 Acceptance: every shipped smart material passes Tier 2a or is covered by an owner-approved exception; portable folder round trip identical; no substitution path

## 5. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 5.1 Update or create documentation covering the implementation
- [ ] 5.2 Write tests covering the new behavior
- [ ] 5.3 Run tests and confirm they pass

## 6. State on 2026-12-22
- Nothing of this task is implemented: `insert_smart_material` raises `NotYetSupported` in every profile, and a material cannot go from one project into another (2.3, 2.5).
- What it can start from: Assets3D keeps a library of materials painted in UzPainter (`SmartMaterials/<Name>/material.json` and `.uzp`), and every mask, grunge, generator and filter they name runs in the production profile (decisions 433 and 435). Its README names the missing portable folder (2.5) as the gap.

## 7. State on 2026-12-23 (decision 438)
- The mechanism is done; section 6 describes the day before. Still open: the UzmiGames recipes and what compares them with the reference program (2.2, 2.6 to 2.8, 3.1, 3.4), which wait for the certified families.
