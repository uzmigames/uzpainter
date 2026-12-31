# 06. Second round: a large creature at 4K, a small one at 2K

The first round (05) left two questions, and two defects that could be seen: fibres that ran across a tooth, and wing
veins that looked like leather. Pictures of 2026-12-31, made with `experiment/detail_experiment.py`, steps `second` and
`second-compare`; same mesh, views and light within each picture. Which letter is which: `experiment/which-is-which.txt`.

## What was compared

| Creature | Texel of its sheet | Versions |
|---|---|---|
| Abyssal Gargoyle, sheet side 8.03 m | 2.0 mm at 4K, 3.9 mm at 2K | today 4K, 2K + detail, 4K + detail |
| Gnawer, 1.56 m long, sheet side 1.99 m | 0.97 mm at 2K, 1.94 mm at 1K | today 2K, 2K + detail, 1K + detail |

The detail is four tiles of 512, one texel of them 0.243 mm on the Gnawer. The Gnawer needed no tile of its own.

## What the pictures show

| View | Result |
|---|---|
| Gargoyle, face, 0.5 m | 4K + detail keeps the pits of the teeth and the painted wrinkles beside the nose that 2K + detail loses, and both have the pores that today's 4K does not |
| Gargoyle, shoulder and wing, 2 m | 4K + detail is as sharp as today and has fine veins on the wing; 2K + detail is a little softer on the scales |
| Gnawer, face, 0.5 m | both versions with detail are finer than today on skin and teeth; small pits painted on the teeth fade at 1K |
| Gnawer, body, 2 m | 2K + detail and today are nearly equal; 1K + detail has softer creases and duller wet lights |
| Gnawer, 4.5 m | nearly the same, 1K a little softer |

## The owner's choice, and the rule

Between unnamed pictures, on 2026-12-31:

| Picture | Choice | It was |
|---|---|---|
| Gargoyle, face, 0.5 m | A | 4K + detail, 2.0 mm a texel |
| Gnawer, face, 0.5 m | C | 1K + detail, 1.94 mm a texel |
| Gnawer, body, 2 m | no difference that matters | |

**So the base sheet gives 2 mm a texel, and the shared detail gives everything finer.** In the first round the Gargoyle
at 2K, 3.9 mm a texel, lost to today's 4K at 2 m, so 4 mm is too coarse. By this rule a creature of the size of the Gnawer
takes a 1K sheet and one of the size of the Gargoyle a 4K sheet. One creature of each size was seen; a head with fine
painted marks may ask for more.

Memory in BC7 and BC5 with mips, computed and not measured, for three maps, the glow at half the side and the weights of
the detail at a quarter:

| Sheet | Today's four maps | With detail |
|---|---|---|
| 4K | 89.5 MB | 74.1 MB |
| 2K | 22.4 MB | 18.5 MB |
| 1K | | 4.6 MB |

The tiles are 0.35 MB each, 1.4 MB for these four, once for the whole game.

## The two defects

- **Fibres across a tooth:** the tile now turns with the long axis of its part, one angle per UV island. The rings are gone.
  On some teeth the fibres still lean on one side, about 30 degrees by eye. The probable cause, not measured: a
  cone unrolled into a fan has no single direction. The angle needs a place in the format.
- **Veins like leather:** a new tile, `tile-vessels.png`, a branching tree that wraps, with vessels as thick as what hangs on
  them. It repeats every 25 cm on the wing, and no pattern was seen.

## Open

- The weights and angles were made by a script from the ID map. In use, UzPainter would write them.
- The cost of the shader in UzEngine is not measured: up to six textures near, four today.
