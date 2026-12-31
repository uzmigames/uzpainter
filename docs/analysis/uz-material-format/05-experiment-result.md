# 05. Result of the first experiment

2026-12-31, on the Abyssal Gargoyle. Pictures only: no engine and no native code. Everything is in `experiment/`.

**Answer: close to the face the detail is clearly better than today. At 2 m today's 4K is still the best. From the game cameras the
three are nearly or quite the same. So the detail layer is worth having, but on a creature this large it does not replace the 4K base.**

**The owner chose** between the unnamed pictures the same day: face, 2K + detail; shoulder and wing, today's 4K.

Look at the `*-ABC.jpg` pictures first; `which-is-which.txt` says which letter is which.

## A number that changes the plan [measured]

The study took about 1 mm per texel for granted. This creature is larger: its sheet covers 8.03 m (34.8 m² of skin on 55 % of the sheet).

| | One texel on the creature |
|---|---|
| 4K base | 2.0 mm |
| 2K base | 3.9 mm |
| Tile, 512 texels over 12.6 cm, 64 repeats | 0.245 mm |

At 2K the Gargoyle is four times coarser than the creatures measured in 01. That is why its painted creases suffer.

## What was simulated

- Three versions, same mesh, rest pose, light (`Render-Comparison-Standard.json`, `ref_match`) and views: **today** (4K masters),
  **2K** (colour averaged in linear light, normals averaged and made unit length again, ORM as data), **2K + detail**.
- The formula of 03: two largest of four weights, slopes added, roughness and light/dark around 0.5. Weights from the ID map, 512 a side.
- Four tiles. Skin (folds and pores) and horn (fibres) are computed. Veins and crust are cut from the creature's own swatches, laid
  small, without what is coarse. All wrap; means are 0.500 to 0.507.
- `look` cannot tile, so the grain is baked into the map. No 8192 sheet holds 0.245 mm for the whole creature. For the two near views
  only the parts in sight were laid on an 8192 sheet: 0.245 mm a texel for the face, 0.49 mm at 2 m, 0.98 mm for the far views.
  The three versions go through the same steps.
- Distance: a view is 0.842 of its distance wide, 1920 pixels. This comes from the dungeon camera in Assets3D,
  `Docs/Direction/art.md`: about 19 m away, 52 degrees down, 80 pixels a metre at 1280. The same file gives a second game camera,
  open maps at 4 to 5 m, so there is a picture at 4.5 m too.
- The detail does not fade with distance here. The far pictures show what the tile's own mips do.

## What was not

- **Cost in the engine**: no shader ran, no time was measured.
- **Light through flesh**: ORM alpha was not made. The wings are opaque in all three.
- **Mips of the engine**: `look` halves the maps by plain averages. No roughness from lost normals, no anisotropic filter.
- **Movement**: still pictures cannot show sparkle or shimmer.
- BC7 and BC5 losses, a perspective camera (`look` has none), the dark light of the dungeon, poses.
- Weights without blood, soot or wet layers: the grain lies on them too.

## Memory, BC7 or BC5 with all mips [arithmetic]

| Version | Maps | MB |
|---|---|---|
| Today | 4 x 4096 | **89.5** |
| 2K, same four maps | 4 x 2048 | 22.4 |
| 2K in the proposed format, no detail | 3 x 2048, glow at 1024 | 18.2 |
| **2K + detail** | the same, weights at 512 | **18.5**, and 1.4 once for the four shared tiles |
| 4K + detail, not rendered | 3 x 4096, glow at 2048, weights at 1024 | 74.1, and the same 1.4 |

The pictures used the glow at the size of the base.

## What the pictures show

| View | Verdict |
|---|---|
| Face, 0.5 m | **Detail wins.** 2K alone is a blur, today is soft, with detail it is skin with folds. No seam of the tile, no visible repeat. But the wrinkles painted beside the nose and the pits of the tooth are gone, and wet spots are more broken up |
| Shoulder and wing, 2 m | **Today wins.** Creases of the crust and the wing are crisp only at 4K. Detail beats plain 2K a little, but it is an even grain and not a drawing |
| Open map, 4.5 m | Nearly equal. Today is a little crisper on the crust when one searches for it. Detail adds almost nothing over 2K |
| Dungeon, 19 m | I cannot tell them apart. Mean difference 0.1 to 0.2 of 255, most of it empty background |
| Far, 20 m | The same. Mean brightness equal within 0.1 of 255 |

**The direction problem is real.** The fibres follow the sheet. On the horns and most tusks they run along the horn, but on one lower
tooth they run across it, and it looks wrong (`face-0.5m`, the tooth in front). Skin and crust have no direction, and there
no turn is seen. A tile with a direction needs an angle per island, or must stay off islands that are turned.

**The region is not always the material.** The wing arm is "Strut" in the ID map, so it got bone fibres, but near the shoulder it is
flesh. Weights must come from the painted layers, not from the ID map alone.

**The vein tile is the weakest.** Its vessels hardly show; it reads as fine wrinkled leather. It needs another round.

**Strength needs care.** My first try used the full relief of the tiles: the wet skin turned dry and the crust lost its shine.
The pictures use about half of it.

## Verdict

- "2K + detail looks better than 4K" is **true only very close**. As a rule for large creatures it fails at 2 m.
- "No worse from afar" is **true** in still pictures, and it is true of plain 2K as well. In the dungeon the 4K of today
  buys nothing that can be seen.
- So these are two separate decisions: the size of the base, by texel size on the creature and by camera; and the detail, for what is seen from
  less than about 2 m (portraits, dialogue, mounts, the player).

## What I would do next

1. The owner chooses from the ABC pictures.
2. One more picture with the same script: **4K + detail** at 0.5 m and 2 m. I expect it to be the best of all, for 74 MB. [guess]
3. Repeat on the Gnawer, 1 mm per texel at 2K. Most creatures are nearer to it than to the Gargoyle, and there the base stays as it is.
4. State the base as millimetres per texel, not as 2K or 4K. About 2 mm looked enough at 2 m, 4 mm did not.
5. Before any shader: an angle per island for tiles with a direction, and weights from the painted layers.
6. Then the engine: cost near and far, light through the wing, and movement.

## Run it again

`python docs/analysis/uz-material-format/experiment/detail_experiment.py` does all steps and deletes the large maps. Three to four minutes for each of
the three render steps with tests running beside it. `look` has no `--threads`, so the script binds itself and `look` to six
processors. The steps were run one by one; the single command was not timed from start to end.
