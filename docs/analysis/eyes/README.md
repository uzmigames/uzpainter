# Better eyes: a prototype to judge by pictures

Pictures: `before-after.jpg` (all three), `glutton.jpg`, `goatfiend.jpg`, `llama.jpg` (large), `maps.jpg` (the colour maps alone).
Same head, same lamp, same camera, today and new. The heads of Assets3D were only read. Nothing here is in a game file yet.

## What is wrong today

| Creature | Texels across the iris today | New | Other faults |
|---|---|---|---|
| Glutton | about 91 (in the 4096 body sheet) | 676 | flat colour with a few straight rays; hard black ring; lids painted on the ball |
| Goatfiend | about 38 (in the 4096 body sheet) | 676 | a white highlight is painted in, it stays still when the lamp moves; blocky pupil |
| Llama | about 240 (own 2048 sheet) | 676 | very dark and grey; the white and the iris hardly differ in depth |

- The eye is a few hundred triangles inside the body sheet, so it gets the texels of plain skin.
- The iris lies on the surface of the ball. A real one lies behind a clear dome (the cornea), so it shifts when you look from the side.
- No shade of the lids on the ball and no wet line where lid and ball meet, so the ball looks stuck in.

## What the prototype does

1. **Maps** (`eye_maps.py`, `eye_sets.py`): one set of 1024 per kind of eye: colour, normal, ORM. The iris is noise in layers, stretched from the pupil to the rim and pushed sideways by slower noise. A dark layer lies at the back and a paler one in front, with soft hollows. No line is drawn and no light is painted. Round, level and upright pupils use the same code.
2. **Pieces** (`eye_pieces.py`): a ball with a cornea, the shade of the lids stored per vertex, and a thin wet edge. The place of the lids is found with rays, so it fits a head that exists.
3. **Shader**: bends the view into the cornea, lights the iris as a bowl, mirrors the room on the wet surface. The Goatfiend also has a glow, on the iris only.
4. Both eyes use one set. The second eye is turned by half a turn, so the two are not mirror images.

`eye_draw.py` draws the pictures; `eye_show.py` is the command (its first lines say how to run it).

## Who does what

| Who | Work |
|---|---|
| UzPainter | An "eye" generator in C++. Settings: pupil shape and opening, five iris colours, colour of the white, blood, age, strands, hollows, width of the dark rim, seed. |
| UzToolbox | Ball with cornea, wet edge and lid shade for a given head; takes the old ball out; writes the LODs. |
| Engine | One eye shader: view bent by the cornea, iris as a bowl, wet reflection, glow. It must also move the lid shade with the head when the eye turns. |

## Memory

One set of 1024 with its mip levels, one byte per texel for each map (BC7 colour, BC5 normal, BC7 ORM): 3 x 1.33 MB = **4 MB**, for both eyes and for every creature that shares the kind of eye. A 512 set for far is 1 MB. For comparison, one body set of 4096 is 64 MB.
Triangles in the prototype: 4,680 for a ball and 2,880 for a wet edge. That is for the pictures. The game version needs far fewer; the number is not tested.

## What is still weak

- The pictures come from a small ray caster on the processor, not from the engine. The engine shader still has to be written and compared.
- Goatfiend: the orange ring round the eye is painted on the skin sheet and it has no lower lid. The new eye does not change that.
  Under the brow the wet edge shows as a faint line on the ball, because no lid is there to hide it.
- Glutton: the skin round the eye keeps its texels, so it looks softer than the new eye beside it. No flesh knob in the inner corner yet.
- Llama: its model is still being made. The mesh is the kept UV file and the maps are the last paint, so this row must be redone when it is ready.
- At game distance the gain is small. The colour and brightness of the iris matter there, not the detail.
  The new irises are a little darker than today's at 2 m; the light settings are easy to raise.
- The lids do not close here: the wet edge and the shade fit the open pose only.
- The owner, seeing the pictures on 2026-12-31: "ainda falta detalhe, veias, enfim ainda falta" (detail and veins are still missing). A second round
  comes before the generator, which the owner ordered on the same day.
