# Human skin: alphas and masks

Task `phase6_human-skin-paint`. The owner, 2026-12-31: alphas and masks for skin, small shadows, make-up and scars, with what the hair of the
horse taught; "ainda n chegamos a uma pintura boa para humano" (we have not come to a good paint for a human yet).

**The aim, his words of the same day: "eu quero uma pintura o mais proxima do concept possivel"** (a paint as close to the concept as possible). The concept
is our own approved set in Assets3D, `Races/Humans/Concept/Parts/Human-Male-Common-Head-{Front-v2,ThreeQuarter-v1,Left-v2,Back-v1}.png`. The way is that of the
horse, whose first coat by numbers was refused and whose second, the approved views laid on the mesh, was loved: colour from the views without their
lamp, lines and pores as relief from our alphas, judged from the same camera beside the view.

Sources, all in Assets3D: `Docs/analysis/human-skin/01` to `05` (measured on one good man, HD Aaron of CC5; his pictures may be compared
with and never copied), `Races/Humans/Docs/direction.md` (review of the base man, points 4, 5, 6, 11).

## What is wrong today

| Seen | Cause |
|---|---|
| Wax: broad smooth lights, no line on the face | Nothing between 1 and 4 mm: fine wrinkles and folds are missing between the sculpt and the pores |
| One grain on forehead, nose, cheek and lid | One pore pattern for the whole face |
| Head brown, body pink | Two sheets painted apart |
| Dry, pale lips; light nostrils; ear like wax | No zones of shine, no dark in the openings |
| Pepper dots on the scalp, brows as bars, beard not seen | Single dots with a ruled edge, no band of single hairs, no soft skin tone under them |
| Scar with a hard edge (our trial of today) | One picture used for colour, relief and shine alike |

## Rules the study measured

- The order of what the eye sees: light, a clean colour, zones of colour; then lines and pores, for the close picture.
- **Small shadows never go into the colour.** That was the worst fault of all (dirty and ill from any distance). They go into the cavity map, which
  takes 30 to 50 % from the shine, and into the occlusion only in nostril, ear, between the lips.
- No pore in the roughness (change under 1 mm at most .005). No blotches between 4 and 16 mm above .6 Lab.
- Slope of the relief .05 to .10 in the face, about .04 on the body.
- Zones are placed in space, by the distance from a point of the face, with an edge 1 to 2 cm soft; never in the UV.

## The library

Each alpha is a 16-bit picture with its size in millimetres. A mark that is placed by hand has up to four pictures of the same outline: relief, colour, shine, and
how much of it there is; never one picture for all.

| Family | Pieces | Size | Goes into |
|---|---|---|---|
| Pores by zone | forehead, nose, cheek, chin, lid, lips, neck, body, back of the hand, palm | cell .2 to .6 mm, pore .1 to .5 mm | relief, cavity; colour at most 1.5 Lab |
| Fine wrinkles, 1 to 4 mm | forehead lines, crow's feet, under the eye, beside the mouth, lip creases, neck rings, knuckles, palm lines | 10 to 90 mm long | relief, cavity |
| Colour zones | blood of cheeks, nose, ears, knuckles; pale bone; neck; lids; spots; freckles; veins | 7 mm to 25 cm | colour |
| Marks | scars: old and flat, raised, stitched, burn, claw; mole, pimple, scratch, bruise | 3 to 90 mm | relief, colour, shine, amount |
| Make-up | shadow of the lid, line of the lid, blush, lips, war paint: stripe, hand, handprint, runes; smeared and worn edges | by the face | colour, shine, amount |
| Hair painted on skin | stubble, beard, cropped scalp, hairline, brow, body hair | hair .05 to .1 mm, 1 to 15 mm long | colour, relief, cavity; a soft tone under it |

## What UzPainter lacks for it

1. **No alphas at all.** `assets/procedural` has dirt, scratches, rust and leather, nothing for skin.
2. **No mark at a place.** A plan lays pictures over the UV or repeats them (`swatch` has a turn and a size). It cannot put one picture on a point of
   the body, in millimetres, with a turn. Scars, wrinkles, make-up and brows need just that.

## How it is made

First a prototype, judged by the owner on a face, then the same in the program (as with the eyes).

- **Every alpha is made by our own code**, from a seed and a few settings. No scan and no picture of others goes in.
- **An alpha** is a function that returns, on a grid with so many texels a millimetre, up to four arrays: `relief` in millimetres (out of the skin is
  positive), `colour` as a change in Lab, `shine` as a change of the roughness, `amount` from 0 to 1. What it leaves out does not change.
  Two more proved to be needed: `keep`, how much of the pores under it stays (a scar has none), and `cavity`. `relief` is final and is not multiplied by `amount`.
- **A mark** is an alpha at a place: a point on the surface, the way that is up, a size in millimetres, a turn, a depth it may reach through (so that a mark
  on the cheek does not land on the ear). It is thrown on the surface along the normal of the point, read per texel in space, so no UV seam cuts it.
- **The bend of the skin**: a line longer than 3 cm follows points on the surface, not a flat picture.

From the horse and the hair cards (Assets3D): hair is drawn strand by strand with a root, a width and a taper, dense low layers first and single hairs last; a band of
single hairs makes a hairline, never a ruled edge; the skin under it takes a soft darker tone; brows of the base man have 3,100 hairs of .14 mm, his stubble 12,140 of 1.6 mm.

## State

- [marks.jpg](marks.jpg), made by [marks.py](marks.py): scars, small marks, make-up and painted hair on flat skin, lit from the side, and the colour alone beside it (2026-12-31).
  Weak still, by our own eyes: the burn folds like cloth, the scales of the cracked lip are patches, the smear is a blob, the short beard shows single pen strokes
  from near, the cropped scalp is a little like fur. Not tried on a body yet.

## The face after the concept, round 2, not finished (2026-12-31)

[face.jpg](face.jpg): concept, new, round 1 (both in the same new light). Made by [place.py](place.py), [project.py](project.py) and [skin.py](skin.py): the
approved views are laid on the head, the lamp is divided out, the lines become relief. The owner saw round 1 and chose to go on this way and correct a list.

- The grey iris was the light, not the map: the picture of the map alone is dark brown, and the eye mirrored the bright room. The room of the test is now dim
  round the camera, with one window; the iris reads dark brown.
- The embossed grain is gone: crossed strokes were too large and too steep. Now small round pores, the fine grain of the concept itself as relief, and the same
  grain as a pigment mottle of about 1 L in the colour. Slope of the grain asked for: .09 to .15.
- A crease has a narrow foot and wide shoulders; the folds of 1 to 5 mm come from the light of the concept. Crow's feet are drawn as a fan of seven.
- The red of the lips has a tone of its own between the edges of the mesh.
- Cavity comes soft from the lines and weakly from the pores. A hard limit drew plates.
- `look` draws no occlusion, so its test maps carry it in the colour. The maps that are delivered never do.

Still wrong, worst first: scraps and pale patches under the nose; black line of the mouth; the whole face 3 to 8 L too dark in the new light; bags under the eyes
too hard; crow's feet thin beside the concept; no wet glints on the nose. Not made yet: the face with a scar and a make-up.

## What made it look like rubber, begun and not finished (2026-12-31)

[rubber.jpg](rubber.jpg): concept | round 2 in `look` | the same maps in UzEngine with its skin model (`engine.py`). Only the first cause was tried.

| Standard deviation, 0.3 to 1 mm (L), 1 to 3 mm (a, b) | Concept | `look` | UzEngine |
|---|---|---|---|
| Nose | 1.23; 0.56, 0.83 | 0.65; 0.14, 0.17 | 0.38; 0.31, 0.36 |
| Cheek | 0.82; 0.47, 0.51 | 0.66; 0.13, 0.16 | 0.47; 0.32, 0.25 |
| Forehead | 1.00; 0.55, 0.82 | 0.73; 0.20, 0.25 | 0.49; 0.41, 0.51 |

- The light inside the skin takes away the moulded edges of the relief, but a third of the fine grain too: from rubber the skin turns to wax.
  The lamp and the film curve differ between the two pictures as well, so not all of the change is its work.
- The colour of the maps is too even: in `look` its red and yellow vary by a fifth to a third of the concept's. [measured; the cure is not tried]
- Weaker in the engine: yellow cheeks and temples (b 4 to 7 too high), red creases, lips 14 L too dark, bright nostrils. Causes not proved.

## Ended here (the owner, 2026-12-31)

"ainda ta ruim, mais vamos parar por aki n e funcao do uzpainter fazer isso": to paint a human face after a concept is not the work of UzPainter. No
finished model uses these maps. What stays in the program is the tool: marks laid at a point by the paint plan and their library (`src/python/PAINT.md`, 9).

If the face is taken up elsewhere: the head was near the concept from afar, and up close it stayed rubber in `look` and wax in the engine. The next step, not
tried in a picture, was to keep the fine colour of the concept at full weight instead of a third (`MIX` in skin.py). The scripts read files of a scratch
folder that were deleted: `project.py cameras` and `lay` make the first of them again.
