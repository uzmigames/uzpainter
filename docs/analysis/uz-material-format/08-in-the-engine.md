# 08. The Gnawer in UzEngine: today's 2K beside 1K with detail

2026-12-31. The first pictures of the format drawn by the engine itself, with the material that `UzPainter.exe detail` writes and
no change to the engine. `experiment/gnawer_engine.py <new folder>` makes all of it again.

![Today 2K, 1K with detail, 1K; face above, body below](gnawer-engine.jpg)

**Answer: it works, and costs next to nothing on this card. At 2 m the three are nearly the same. At 0.5 m the detail makes the 1K
better on shell, skin and teeth, but not on the muscle, where today's 2K is clearly better.**

## What the picture shows

Columns: today 2K without detail, 1K with detail, 1K without. Same mesh, camera and light; views 0.5 m and 2 m wide.

| Part, at 0.5 m | 1K + detail against 1K | against today's 2K |
|---|---|---|
| Shell | fine cracks where the 1K is smooth | as fine, other cracks, softer painted edges |
| Skin of the jaw | folds and pores where the 1K is blurred | finer grain, softer painted marks |
| Teeth | light fibres | nearly equal |
| Muscle, tongue | thin veins, some cross a strand like a crack, and a few end at a seam of the UV | **worse**: today's painted fibres are gone, and the wet lights are broad and smooth |

The veins that end probably stop at the borders of UV islands, where a tile laid by UV breaks. No other seam was seen. The sheet is
1.987 m wide, so a tile of 12.5 cm repeats 15.9 times and the vessels of 25 cm 7.9 times.

## Checks
- The 1K maps, inside the islands, against a plain average of the 2K: means equal within 0.4 of 255 (roughness 92.1 and 92.4, AO 192.8
  and 192.9). The three have one basis for the light; the green of tiles and base points the same way (slopes against dark and light).
- The engine loaded all ten textures, the weights, angles and tiles as numbers and not as sRGB.

## Cost [measured]

GPU time from `--run-manifest`, 1920 x 1080, RTX 4090, 700 frames a run, median of three runs in turns.

| Pass `GBuffer`, where the material runs | today 2K | 1K + detail | 1K |
|---|---|---|---|
| face, 0.5 m wide, most of the screen | 0.098 ms | 0.102 ms | 0.098 ms |
| 10 m away | 0.020 ms | 0.021 ms | 0.018 ms |

The whole frame, 8.5 to 8.7 ms near and 4.1 to 4.3 ms far, varies more between runs than the versions differ. One run was disturbed
(85 ms a frame); the median leaves it out. A weaker card was not measured.

Cooked files, computed from their sizes: today 22.4 MB; 1K + detail 5.8 MB with the glow at full size, and 1.4 MB once for the four tiles.

## Gaps
- **Muscle needs a tile of fibres** that turns with its part, in place of vessels, or this set needs a 2K base.
- **`cook-uzengine` has no place for linear maps of four channels.** The weights, angles and tiles were cooked with the engine's
  `uzcook.exe --formats` (BC7, `srgb` false). In our tool it belongs in the list of roles of `src/export/cook_uzengine.cpp`, with a
  target for it in the `uzengine` preset, free of the rules that every map has the size of the albedo and no alpha.
- One creature, one light, still pictures: shimmer in movement was not looked at.
