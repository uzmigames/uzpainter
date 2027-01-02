# Alphas laid on a finished model

Task `phase7a_alpha-at-a-point`. The mantle of the Ember Mage with five stamps (`src/python/PAINT.md`, section 10), 4096 texels, 0.34 mm a
texel. A test paint: the finished model did not change.

![The mantle](mantle.jpg)

| Stamp | Alpha of UzMesh | `size`, `depth` | Width |
|---|---|---|---|
| sun on the back | `Sun_Two_Rays` | 1.8, 0.6 | 101 mm |
| knot on the shoulder | `Knot_Three_Loops` | 0.9, 0.7 | 49 mm |
| two studs | `Stud_Beaded` | 1, 1 | 18 mm |
| three cross stitches | `Cross_Stitch` | 1.4, 1 | 15 mm |

What it taught:

- Metal laid on painted cloth shows the weave. `smooth` on the fill of the metal takes the painted relief away under its mask; the
  embroidery that is painted here already stays as it was.
- The weave must be in the painted height for that. In a Normal map that holds the finished paint it cannot be taken away.
- Beads of 1 mm on a stud are three texels wide here: they read as beads from a hand's width and no nearer.

# Alphas all over a region

Task `phase7b_repeat-and-scatter`. The trousers of the Moon Knight, 4096 texels; a test paint, the finished model did not change.

![The trousers in five cloths](garments.jpg)

Above: `Herringbone` of our own, threads of 1.5 mm; studs in a row on the straps, dents scattered over the knees. Below: `Chain_Mail`,
`Quilted_Diamonds` and `Knitted_Wool` of our own, `Scales_Dragon` of UzMesh at half its size. The eight cloths of the program:

![The cloths](cloths.jpg)

What it taught:

- Unwrapping a whole garment in one piece for its pattern took more than two minutes and was given up. The islands of its UV are
  panels already; laying them flat and sewing them where they fit takes no time that one notices. One paint took 38 s, most of it the maps.
- 616 cm of cuts break the pattern here. They lie on the insides and the back, where the UV was cut, and read as seams.
- Threads of 1.5 mm are four to six texels wide here. Finer cloth belongs to the fine detail (`src/detail/DETAIL.md`).

# Even threads on a crumpled mesh

Task `phase7f_even-cloth`. The same trousers, 4096 texels: on the left each triangle of the mesh turns the threads its own way, on the
right `even_cm` is 8, the default.

![Chain mail and quilting, before and after](even.jpg)

- To settle the flat panels alone (true lengths against even bending) helped little: the lengths themselves follow every small fold. They
  are now measured on the surface without the folds smaller than `even_cm`, which took a turn of a thread from one triangle to the next
  of 10.3 degrees (9 of 10 edges have less) to 4.0. That was measured on the smoothed surface, before the size was set right again.
- The price is in the folds: 90 % of the area is stretched by less than 1.30 instead of 1.19.
- Lines still bend beside folds that are deeper than that, and the corners of the outline are the mesh itself: no paint changes them.

# Lines on the surface

Task `phase7c_line-on-the-surface`. The mantle of the Ember Mage, 4096 texels; a test paint, the finished model did not change.

![A band of knots, cords, chains and frames on the mantle](lines.jpg)

| Stamp | What it is | `size` or profile | Lines |
|---|---|---|---|
| band | `Knotwork_Three` of UzMesh | 1.7, depth 0.8 | 1 of 57 cm, 10 pictures |
| cords | profile `round` | 5 mm wide, 2.4 mm high | 2, together 114 cm |
| row of stitches | `Saddle_Stitch` of UzMesh | 0.6 | 1 of 62 cm, 49 pictures |
| chains | `Chain_Curb` of UzMesh, a `Stud_Beaded` at each end | 0.6 | 5, together 52 cm, 37 pictures |
| frames | profile `flat`, closed, sharp corners | 4.5 mm wide, 1.4 mm high | 3, together 44 cm |

The ground is `Herringbone` of our own. Each texel is 0.34 mm wide.

What it taught:

- Where the points lie decides how good a line looks. Points at one height over the crumpled hem bent the band at every fold; points on
  a plane over the hem gave even lines.
- A wide picture is still squeezed on the inner side of a sharp fold, as the third knot of the picture at the top right shows. A
  narrow cord is not.
- An open band ends in a straight cut. `taper_mm`, `fade_mm` or a stamp on its end hide it.

# The library on a garment

Task `phase7d_alpha-library`. The mantle again, as leather, 4096 texels; a test paint, the finished model did not change.

![The mantle in leather, with a thong, a seam, ornaments and runes](leather.jpg)

`Leather_Pebbled` of our own at 1.6 times its size, `Braid_Of_Three`, `Double_Stitch`, `Laurel`, `Scrolls_Mirrored`, `Sun_With_Face`,
`Rivet_Faceted` and three runes, which go into the leather. All 199 alphas are in `docs/alphas/README.md`.

What it taught:

- The test of the joins found a tile that did not join, `Crossing_Wrinkles`: a step of 0.02 mm, which shows as a line under low light.
  It stayed out.
- A grain with a few deep creases shows at once how its tile repeats. Creases of nearly the same depth do not.
- The library takes 66 MB, and its pictures cannot be packed further. The installer of 0.2.0, without it, has 57 MB, so the next one
  will have about 123 MB. That is a sum and not a measurement.

# With a brush

Task `phase7e_brush-strokes`. The white Destrier, 4096 texels of 0.9 mm; a test paint, the finished model did not change.

![War paint on the white horse, and the horse brushed all over](strokes.jpg)

Above: 43 strokes by points. The red and the blue ones are laid twice, with `Tip_Noise_Fine` for the ground and with `Tip_Bristle_Dry`
for the hairs of the brush; the hand with `Tip_Sponge`, the drips with `Tip_Round_Hard`. Below: 9441 strokes that `fill` the whole body along the back,
in two colours by `chance`.

What it taught:

- Few prints with much paint look like stamps, many with little look like a brush: `every` 0.04 to 0.06 and `flow` about 0.5 for the
  dry tip. With a `flow` of 0.16 the paint was hardly to be seen.
- `vary` of `flow` makes the paint run dry and come back along a stroke; `place_mm` breaks the lines of the hairs.
- The same strokes with two tips, and a second colour by `chance`, look painted. One tip in one colour looks printed.
- A hard edge grows with every print when the tip is softened to the size of a texel first: a stroke of 10 mm was half a texel too wide.
  Four looks a texel with a sharper tip keep it within 2 % of its area.
- Time, one run each on a busy computer: 30.3 s without strokes and 69.3 s with the 9441, 883 m long; so about 4 s for a thousand of
  this size. It was 111.9 s before the smoothing of each way stopped starting threads of its own and prints out of reach were skipped.
