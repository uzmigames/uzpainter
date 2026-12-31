# 440. The tasks of the equality plan are archived, and what production still needs is eight small tasks

**Status**: accepted (owner, 2026-12-23)
**Date**: 2026-12-23
**Related Tasks**: phase6_vein-and-cell-masks, phase6_relief-and-cavity-masks, phase6_creature-bake, phase6_look-without-blender, phase6_detail-in-the-review, phase6_repaint-stays-local, phase6_release-folder, phase6_uzengine-check, phase6_update-accepted-paint, phase6_id-map-repair, phase6_character-paint

## Context

Decision 439 moved 52 open tasks of the earlier goal, equality with the reference program, to the author folder `waiting`. Asked about them on 2026-12-23, the owner ordered: "arquiva e cria tasks do que ainda n foi implementado q faz sentido implementar" (archive them and create tasks for what is not implemented yet and makes sense to implement).

What makes sense was read from what the creatures of Assets3D still do outside UzPainter: the scripts copied from one creature to the next, the steps that start Blender, and the painters' findings of 2026-12-23.

## Decision

1. **The 52 tasks are archived, unfinished.** Each says so at its top, with the number of items not done; their boxes stay open. This replaces point 4 of decision 439.
2. **Eight tasks take their place:**

| Task | Why |
|---|---|
| `phase6_vein-and-cell-masks` | seven creatures grow their veins, and six their cell nets, with a copied Python script |
| `phase6_relief-and-cavity-masks` | five creatures measure the relief of the high with a script of their own, and six build masks from the AO map by hand |
| `phase6_creature-bake` | a creature is baked several times with longer and longer rays, joined by a script, and its high passes through Blender for the ID colours |
| `phase6_look-without-blender` | every look at a paint starts Blender |
| `phase6_detail-in-the-review` | gloss and fine detail, which the owner judges, are measured by a script outside `review` |
| `phase6_repaint-stays-local` | two small differences outside a repainted region have no known cause |
| `phase6_release-folder` | the painters' copies of the program are made and renewed by hand |
| `phase6_uzengine-check` | the owner wants the finished models tested in UzEngine, and nothing checks that their set loads there |

3. **What gets no task, and why.** GPU baking: the rays are 13 to 27 s of a bake of 24 to 53 s. UV tiles, paint strokes, anchors, vector and text sources, the Iray-like render, and the bent normal, height and opacity bakes: no creature uses them. Each comes back as a small task when an asset needs it.

## Consequences

- An archived task no longer means a finished one: read its section 0. The capability manifest and the refusal messages keep naming the archived tasks as the record of what is missing.
- `phase5.5_clean-history` is archived with the others. Whether to do it stays the owner's decision.

## Amendment (2026-12-23): asked the session that paints

The owner ordered the painting session of Assets3D to be asked what else is worth implementing. Its answers were checked against its files and this program.

- **Two tasks more.** `phase6_update-accepted-paint`: three accepted pieces were painted again from the start to get version 2 of the smart masks. `phase6_id-map-repair`: two creatures repaired their ID map with scripts of their own, during the paint.
- **Four tasks grew by an item:** the eye in `phase6_vein-and-cell-masks`, a close view per region in `phase6_look-without-blender`, a texture set of any name in `phase6_detail-in-the-review`, before and after side by side in `phase6_repaint-stays-local`.
- **Already done, and in the painters' copy:** 8-bit sets and `--negative-z` in `cook-uzengine`, and another try when a map to be renamed is held by another program (`phase6_cook-and-export-fixes`).
- **Order:** update-accepted-paint, detail-in-the-review, repaint-stays-local, relief-and-cavity-masks and vein-and-cell-masks, look-without-blender, id-map-repair, creature-bake, release-folder. `phase6_uzengine-check` is last: no delivery loads its set in UzEngine yet.

## Amendment (2026-12-23): the playable characters

Their session answered from the design, before any bake or paint. One task more, `phase6_character-paint`, after id-map-repair: its last item waits for the first accepted body. Regions chosen by the baked ID and colours by `recolor` are there already.

## Amendment (2026-12-23): the review is slow

`phase6_repaint-stays-local` found both causes and gave two items away: before and after side by side to `phase6_look-without-blender`, and the 2 to 2.5 minutes of a review to a small task of its own, `phase6_quick-review`, after id-map-repair.

The owner put two more in front on 2026-12-23, because the program took the processor from the asset sessions: `phase6_uv-pack-cpu`, done the same day (issue #1), and `phase6_bake-on-gpu`, which comes next, before the rest of `phase6_relief-and-cavity-masks`.
