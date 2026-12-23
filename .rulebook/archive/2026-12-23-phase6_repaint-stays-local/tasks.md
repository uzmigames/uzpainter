## 1. Implementation
- [x] 1.1 The cause of the texels that change far from the repainted hands of the Glutton: they lie between the UV islands. The export fills them with the nearest island, the skin, and the ID map gives them the colour of another region. Without that filling the height of every other region is the same in all its texels. Two causes beside it: attempt a1 read another ID map (436f9ece, not 4383753e), and the Normal reads the texel next to it, across the border of a region
- [x] 1.2 The cause of the 1-code difference of the Normal map between a corrected project and a new one: the height is stored in 16 bits after every layer, also where its mask is black, so one layer more or less moves it a step. The accepted Broodling holds two root layers the plan does not name (`Layer 1`, `Seam fallback`): 4.07 % of the texels at 1024. A new project of its plan and the same one repainted have the same bytes. Not a defect: it is the recorded arithmetic of the profile, and a registered profile does not change
- [x] 1.3 The defect corrected: the numbers of a region, in `review` and in `changed`, count the UV islands only. The test's Horn read a roughness of 0.4 at its 10th percentile before, and holds 0.6 everywhere
- [x] 1.4 `paint ... --maps` compares with the newest earlier maps of the same size in the folder and reports the changed texels per region, with `over_2`
- [x] 1.5 Test: a region repainted in a project of two islands leaves the other one byte for byte
- [x] 1.6 The look before and after, side by side: moved to `phase6_look-without-blender` 1.7, which makes the look
- [x] 1.7 The review of a finished creature in seconds: moved to `phase6_quick-review`

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation: `src/python/PAINT.md` §3, §5, §6, `src/review/REVIEW.md` §2, changelog fragment `repaint-stays-local`
- [x] 2.2 Write tests covering the new behavior: `tests/supervisor/test_paint_plan.py::test_a_repaint_says_where_the_maps_changed`
- [x] 2.3 Run tests and confirm they pass
