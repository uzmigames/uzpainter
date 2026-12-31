# `eye`: the maps of an eye

`UzPainter.exe eye <settings.json> --out <folder> [--size 256|512|1024|2048]` paints the maps of one kind of eye from named settings and a
seed. No image is used. The size is 1024 if not given. It runs on the processor; `UZP_THREADS` sets how many threads, and the bytes do not
depend on it. Examples: `assets/eyes/`. Pictures on heads: `docs/analysis/eyes/`.

## Files it writes

| File | Holds |
|---|---|
| `<name>_BaseColor.png` | colour, sRGB |
| `<name>_Normal.png` | normal, green up |
| `<name>_ORM.png` | red occlusion, green roughness, **blue height, not metal**: 255 is 0.03 of the iris' half width |
| `<name>_Emissive.png` | only when `glow` is above 0: the iris, and a third of it for the vessels |
| `<name>_eye-report.json` | `uz/eye-report/1`: all settings with the defaults, and the maps of the set with their SHA-256 |

Files with these names are written over. If the set does not glow, an `<name>_Emissive.png` from an earlier run is **removed**, because it no
longer belongs to the set. Other files in the folder are not touched. A wrong setting is refused with its name, and nothing is written.

The picture shows the eye from the front, pupil in the middle. The iris is true to size and takes `share` of the width. The white is drawn
together, so that the picture holds the ball up to `reach` degrees. The second eye takes the same set, turned by half a turn.

## Settings (`"schema": "uz/eye/1"`)

`name` is needed; every other setting has a default. Lengths are in half widths of the iris. Colours are `[red, green, blue]`, 0 to 255, sRGB.

| Setting | Range | Default | What it is |
|---|---|---|---|
| `name` | text | none | begins the names of the files |
| `seed` | 0 to 4294967295 | 1 | another number gives another eye of the same kind |
| `share` | 0.3 to 0.8 | 0.66 | part of the picture's width that the iris takes |
| `iris` | 0.2 to 0.95 | 0.5 | half width of the iris, in radii of the ball |
| `reach` | 80 to 120 | 95 | degrees from the middle to the edge of the picture |
| `pupil` | `round`, `level`, `slit` | `round` | its shape |
| `open` | 0.3 to 1.5 | 1.0 | how wide the pupil is open |
| `ragged` | 0 to 0.1 | 0.012 | how uneven its edge is |
| `ruff` | 0 to 0.15 | 0.030 | width of the dark beads at its edge |
| `granules` | 0 to 400 | 0 | lumps that hang into it, above and below (llama, goat, horse) |
| `deep` | colour | [60, 34, 18] | the back of the iris |
| `mid` | colour | [140, 90, 45] | its strands |
| `light` | colour | [214, 170, 104] | the palest strands |
| `inner` | colour | [150, 84, 34] | the second colour, round the pupil |
| `inner_width` | 0 to 1 | 0.22 | how far that colour goes |
| `rim` | colour | [30, 18, 14] | the dark rim |
| `hole` | colour | [5, 4, 4] | the pupil |
| `rim_width` | 0 to 0.5 | 0.16 | width of the dark rim |
| `strands` | 0.1 to 4 | 1.0 | how many strands |
| `thick` | 0.2 to 4 | 1.0 | how wide they are |
| `wander` | 0 to 3 | 1.0 | how much they bend |
| `contrast` | 0 to 3 | 1.0 | how much their colours differ |
| `tissue` | 0 to 1 | 0.6 | soft flesh between and over them; more gives fewer pale thin strands and less relief |
| `crypts` | 0 to 80 | 14 | large hollows |
| `slits` | 0 to 400 | 40 | small hollows |
| `collar` | 0.02 to 0.8 | 0.30 | where the ring lies: 0 the pupil, 1 the rim |
| `wreath` | 0 to 2 | 1.0 | how strong the ring is |
| `furrows` | 0 to 2 | 0.5 | how deep the round furrows are |
| `flecks` | 0 to 100 | 7 | spots of pigment |
| `net` | 0 to 1 | 0.0 | a dark net over parts of the strands (reptile) |
| `mottle` | 0 to 1 | 0.35 | how much the colour changes from place to place |
| `white` | colour | [206, 192, 172] | the white |
| `corner` | colour | [176, 118, 100] | the flesh at its edge |
| `fresh` | colour | [178, 34, 28] | young vessels |
| `old` | colour | [104, 24, 44] | old vessels, and the deep ones |
| `faded` | colour | [196, 112, 92] | pale vessels |
| `blood` | 0 to 1 | 0.35 | how red the skin is and how strong the vessels are |
| `trunks` | 0 to 40 | 3 | thick vessels, from the corners |
| `veins` | 0 to 200 | 26 | middle vessels; about a third lie deep and blurred |
| `vein_width` | 0.2 to 4 | 1.0 | width of all but the finest |
| `capillaries` | 0 to 5000 | 500 | the finest vessels; a fifth more of them, weak, lie beside the iris |
| `age` | 0 to 1 | 0.35 | yellow patches |
| `glow` | 0 to 1 | 0.0 | how much the iris glows |
