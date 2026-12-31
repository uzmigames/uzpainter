## 1. Implementation
- [x] 1.1 A list and a picture of the patches of each colour smaller than a given area in square centimetres, followed over the UV seams on the surface — `id-map-report.json` and `id-patches.png` (337a4f11)
- [x] 1.2 A repaired copy: a small patch takes the colour round it, for the colours named; the map given is only read — `--fill` (337a4f11)
- [x] 1.3 Borders between colours smoothed inside each UV island, by a width in centimetres — `--smooth` (337a4f11)
- [x] 1.4 Named places labelled again: a box and the colours allowed in it, from a file of labels per face of the high — `--boxes`, `--high`, `--labels` (337a4f11)
- [x] 1.5 Compared with the repaired ID maps of the Glutton and of the Colossus: texels that agree, and what differs named — Colossus 99.97 % of the covered texels, Glutton 99.91 %; the differences are named in `src/surface/SURFACE.md` §5. The corrected labels of the Glutton were not kept, so they were read back from its repaired map

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits) — `src/surface/SURFACE.md` §5, the row in `README.md`, and an entry straight in `CHANGELOG.md`, as the owner wishes
- [x] 2.2 Write tests covering the new behavior — `tests/surface/test_ids.py`, a case for each item
- [x] 2.3 Run tests and confirm they pass — the seven of `test_ids.py`
