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
