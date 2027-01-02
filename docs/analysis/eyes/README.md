# Better eyes: a prototype to judge by pictures

Pictures: `before-after.jpg` (all three), `glutton.jpg`, `goatfiend.jpg`, `llama.jpg` (large), `maps.jpg` (the colour maps alone).
Same head, same lamp, same camera, today and new. The heads of Assets3D were only read. Nothing here is in a game file yet.

## What is wrong today

| Creature | Texels across the iris today | New | Other faults |
|---|---|---|---|
| Glutton | about 91 (in the 4096 body sheet) | 532 | flat colour with a few straight rays; hard black ring; lids painted on the ball |
| Goatfiend | about 38 (in the 4096 body sheet) | 676 | a white highlight is painted in, it stays still when the lamp moves; blocky pupil |
| Llama | about 240 (own 2048 sheet) | 676 | very dark and grey; the white and the iris hardly differ in depth |

- The eye is a few hundred triangles inside the body sheet, so it gets the texels of plain skin.
- The iris lies on the surface of the ball. A real one lies behind a clear dome (the cornea), so it shifts when you look from the side.
- No shade of the lids on the ball and no wet line where lid and ball meet, so the ball looks stuck in.

## What the prototype does

1. **Maps** (`UzPainter.exe eye`, source in `src/eyes`, settings in `assets/eyes/*.json`): one set of 1024 per kind of eye: colour, normal, and occlusion/roughness/height. An eye has no metal, so the height takes that channel.
   - **Iris**: about 3,000 strands, laid from the back to the front. They bend with noise and part round hollows, so they gather into bundles. A ring ties them together, a second colour lies round the pupil, and there are furrows, spots of pigment, an uneven dark rim and dark beads at the pupil.
   - **Llama**: lumps hang into the level pupil, above and below. **Goatfiend**: a fine dark net lies over the strands.
   - **White**: trees of vessels are grown. They enter at the corners and under the lids, wind, fork and thin towards the iris. Deep violet ones lie blurred below, red ones on top, fine ones between. The skin has yellow, pink and grey patches and a faint relief.
   - Every feature is a named setting with a seed. Nothing is drawn by hand, no image is used.
2. **Pieces** (`eye_pieces.py`): a ball with a cornea, the shade of the lids per vertex, a thin wet edge, and a knob of flesh at the inner corner (Glutton and Llama). The lids are found with rays, so it fits a head that exists.
3. **Shader**: bends the view into the cornea, lights the iris as a bowl, lets tall strands shift and throw a small shadow, mirrors the room on the wet surface. The Goatfiend also glows, its vessels a little.
4. Both eyes use one set. The second eye is turned by half a turn, so the two are not mirror images.

**On the real mesh** (2026-12-31): UzToolbox's `eye.fit` put these pieces into a test Glutton with four levels of detail, and [glutton-fitted.jpg](glutton-fitted.jpg) shows that mesh beside today's, drawn by `eye_fitted.py` with the same shader. Per eye: 684 + 360 + 128 triangles near, 60 on the last level. The finished model is not changed. The owner approved it the same day; what the engine is asked for: [shader-request.md](shader-request.md).

`eye_draw.py` draws the pictures; `eye_show.py` is the command (its first lines say how to run it). The cameras stand closer than in the first round, for today and new alike.

## Who does what

| Who | Work |
|---|---|
| UzPainter | The generator `eye`, in C++ (done). Settings: pupil shape and opening, five iris colours, colour of the white, blood, age, strands, hollows, ring, furrows, spots, lumps, net, width of the dark rim, vessels (trees, width, capillaries, three colours), seed. Names, ranges and defaults: `src/eyes/EYES.md`. |
| UzToolbox | Ball with cornea, wet edge, flesh knob and lid shade for a given head; takes the old ball out; writes the LODs. |
| Engine | One eye shader: view bent by the cornea, iris as a bowl, wet reflection, glow. It must also move the lid shade with the head when the eye turns. |

## Memory

One set of 1024 with its mip levels, one byte per texel for each map: 3 x 1.33 MB = **4 MB**, for both eyes and for every creature that shares the kind of eye. A set of 2048 is **16 MB**, one of 512 (far) is 1 MB. For comparison, one body set of 4096 is 64 MB. These are calculated, not measured in the engine.
Tried on the Glutton with the iris about 490 pixels wide on the screen: 1024 and 2048 look the same. The iris has 532 texels there in the 1024 set, so 1024 is enough up to that size.

Triangles in the prototype: 4,680 for a ball, 2,880 for a wet edge, 8,192 for a flesh knob. That is for the pictures. The game mesh of `eye.fit` has 684, 360 and 128 near, and looks the same in the views drawn.

## What is still weak

- Very close, the edge of the orange ring round the Glutton's pupil is a little hard on one side.
- The white right beside the iris stays almost clean, with a few very fine vessels. The white of the Llama is plain, except at the corner.
- The knob is a simple lump. It has no fold of skin beside it that reads as one.
- The bright wet line on the lower lid of the Glutton has a hard, stepped edge in these pictures. In UzEngine it is soft ([glutton-engine.jpg](glutton-engine.jpg)).
- The orange ring round the Goatfiend's eye is painted on its body sheet. It is soft and flat beside the new eye, and this work does not change it.
- At 2 m the irises of the Glutton and the Llama are brighter than today's and read well; the Goatfiend's is about the same. This is judged by eye, not measured.
- Llama: its model is still being made. The mesh is the kept UV file and the maps are the last paint, so this row must be redone when it is ready.
- The lids do not close here: the wet edge, the knob and the shade fit the open pose only.
- The owner on the first round, 2026-12-31: "ainda falta detalhe, veias, enfim ainda falta". On the second round, the same day: "Aprovado, corrigir no gerador". The pictures here are the third round, made with the C++ generator: no more strands that look like straw, thick vessel trunks, round lumps in the Llama's pupil.
