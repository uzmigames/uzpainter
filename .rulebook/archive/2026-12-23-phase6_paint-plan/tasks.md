## 1. Implementation
- [x] 1.1 The file format uzpainter/paint/1, checked whole before anything changes, every problem in one message
  - Note (2026-12-23): `src/python/paint_plan.cpp` (`Reader`), rules in `src/python/PAINT.md`; `test_a_wrong_plan_makes_nothing_and_says_all_of_it`.
- [x] 1.2 The project built from it: mesh, baked maps, channels, regions, layers, masks, glow
  - Note (2026-12-23): the Broodling (8 regions and glows, 99 layers) made from one plan in 15 s, release build.
- [x] 1.3 Repaint of named regions in an existing project, the others untouched
  - Note (2026-12-23): `--only <name>[,<name>...]` takes regions and glows; `test_a_plan_makes_the_project_and_repaints_one_region`.
- [x] 1.4 A quick look: export at a small size from the same command
  - Note (2026-12-23): `--maps <dir> --size <texels>`; one region repainted and the five maps at 1024 in 48 to 54 s.
- [x] 1.5 Proof on a finished creature: the same maps as its Assets3D script
  - Note (2026-12-23): the Broodling (99 layers) painted from one plan, its five maps at 4096 against those of its own project: BaseColor, ORM, AO and Emissive identical; Normal differs by at most 1 of 255 codes, on 4.3 % of the texels, scattered and in both directions; cause not found.

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
  - Note (2026-12-23): `src/python/PAINT.md`, `docs/architecture/10-python-api.md`, the usage of `src/main.cpp`, fragment `.rulebook/changes/paint-plan.md`.
- [x] 2.2 Write tests covering the new behavior
  - Note (2026-12-23): `tests/supervisor/test_paint_plan.py`.
- [x] 2.3 Run tests and confirm they pass
  - Note (2026-12-23): `tests/supervisor/test_paint_plan.py` and the smart preset tests pass.
