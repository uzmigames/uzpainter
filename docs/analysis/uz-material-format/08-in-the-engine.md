# 08. The Gnawer in UzEngine: today's 2K beside 1K with detail

2026-12-31. The first pictures of the format drawn by the engine itself, with the material that `UzPainter.exe detail` writes and
no change to the engine. `experiment/gnawer_engine.py <new folder>` makes all of it again.

![Today 2K, 1K with detail, 1K; face above, body below](gnawer-engine.jpg)

**Answer: it works, and costs next to nothing on this card. At 2 m the three are nearly the same. At 0.5 m the detail makes the 1K
better on shell, skin and teeth, and now on the muscle too, with a tile of fibres in place of the vessels. There it comes close to today's 2K,
which stays ahead on one broad strand, where the fibres run slantwise (Gaps).**

## What the picture shows

Columns: today 2K without detail, 1K with detail, 1K without. Same mesh, camera and light; views 0.5 m and 2 m wide.

| Part, at 0.5 m | 1K + detail against 1K | against today's 2K |
|---|---|---|
| Shell | fine cracks where the 1K is smooth | as fine, other cracks, softer painted edges |
| Skin of the jaw | folds and pores where the 1K is blurred | finer grain, softer painted marks |
| Teeth | light fibres | nearly equal |
| Muscle | bundles of fibres and thin broken wet lights where the 1K is smooth, with broad ones | close: as fine, but today's painted marks are softer, and on one broad strand the fibres run across it |
| Tongue, lining | hardly a difference: the skin tile at 0.4 | softer |

No seam of the UV was seen on the muscle; the vessels of the first picture stopped at some. The sheet is 1.987 m wide, so a tile of 12.5 cm
repeats 15.9 times.

## Checks
- The 1K maps, inside the islands, against a plain average of the 2K: means equal within 0.4 of 255 (roughness 92.1 and 92.4, AO 192.8
  and 192.9). The three have one basis for the light; the green of tiles and base points the same way (slopes against dark and light).
- The engine loaded all ten textures, the weights, angles and tiles as numbers and not as sRGB (first run, cooked by `uzcook.exe`). In this picture
  they come from `UzPainter.exe cook-uzengine --linear`, and grain, fibres and turns show as they should.

## Cost [measured]

GPU time from `--run-manifest`, 1920 x 1080, RTX 4090, 700 frames a run, median of three runs in turns.

| Pass `GBuffer`, where the material runs | today 2K | 1K + detail | 1K |
|---|---|---|---|
| face, 0.5 m wide, most of the screen | 0.098 ms | 0.102 ms | 0.098 ms |
| 10 m away | 0.020 ms | 0.021 ms | 0.018 ms |

These are of the first run, with the vessels. The near view measured again with the fibres: 0.100 ms for today, 0.105 ms for 1K + detail.

The whole frame, 8.5 to 8.7 ms near and 4.1 to 4.3 ms far, varies more between runs than the versions differ. One run was disturbed
(85 ms a frame); the median leaves it out. A weaker card was not measured.

Cooked files, computed from their sizes: today 22.4 MB; 1K + detail 5.8 MB with the glow at full size, and 1.4 MB once for the four tiles
it uses.

## Gaps
- **One angle per UV island is too coarse for this muscle.** On most strands the fibres run along the strand. On the broad strand at the corner
  of the mouth they run slantwise across it, probably because its island holds parts that point other ways. `_DetailTurn` already has room for
  an angle at each texel; `src/detail/turn.cpp` gives a whole island one. Not changed: an angle that turns inside an island pulls the tile out
  of shape, and that has to be tried first.

  ![Muscle: today 2K, 1K with detail](muscle-one-angle.jpg)
- **A set has room for four tiles.** With skin, crust, horn and muscle the vessels are left out, so the lining of the mouth takes the skin at
  0.4, as the gum does. Vessels on the lining alone were not looked at.
- One creature, one light, still pictures: shimmer in movement was not looked at.
