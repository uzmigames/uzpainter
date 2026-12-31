# Tools over a mesh's surface (`UzPainter.exe masks`, `transfer`, `merge`, `id-map`)

These commands work on a mesh texel by texel. They need no GPU, no window, no project and no
reference program. Distances are centimetres on every mesh, whatever its unit.

```
UzPainter.exe masks low.fbx --recipe masks.json --out folder [--parts parts.json] [--id id.png]
                    [--high high.fbx] [--maps folder] [--material name] [--size 4096] [--padding 16]
                    [--unit-cm 1] [--high-unit-cm 1]
UzPainter.exe transfer lod2.fbx --from low.fbx --maps folder --out other-folder [--normal-format opengl|directx]
                    [--within 1.0] [--size 2048] [--padding 16] [--material name] [--from-material name]
                    [--unit-cm 1] [--from-unit-cm 1]
UzPainter.exe merge plan.json --out folder [--variant name]
UzPainter.exe id-map low.fbx --id id.png --out folder [--legend legend.json] [--smallest 2] [--fill Skin,Plate]
                    [--smooth 0.4] [--boxes boxes.json --high high.fbx --labels labels.npy]
                    [--material name] [--unit-cm 1] [--high-unit-cm 1]
```

They print their report on stdout. Python has the first two as `uzpainter_native.surface.part_masks` and
`uzpainter_native.surface.transfer_maps`, MCP as `mesh_part_masks` and `mesh_transfer_maps`.

Exit status: 0 done, 1 failed with the reason on stderr and nothing written, 2 usage error.

## 1. In

**The mesh**: FBX, glTF/GLB or OBJ. Its transforms are applied, and points at the same place are one point.
The unit is the file's; an OBJ states none and is read as centimetres. `--unit-cm` gives the centimetres
per unit of the file instead, 100 for an OBJ in metres. A mesh with several materials needs `--material`:
the masks are of the sheet of one, and may name parts of the others.

**The parts**, for `masks`: the file `uv unwrap` reads (`src/uv/UV.md` §1), a name per face. Without `--parts` each
object of the mesh is a part.

**The ID map**, for masks that name a colour: any size, sampled at the texel's place.

**The high mesh** (`--high`), for `relief` and for a grain along the folds: the detailed mesh the low was made
from, in the same place. It needs no UVs. A texel takes the nearest point of the high that faces its way.

**The baked maps** (`--maps`), for `map`: a folder of PNG files on the UVs of the low, of any size.

## 2. Part masks

The recipe, `uzpainter/part-masks/1`, is a list. Every mask is one 16-bit grey PNG, `<name>.png`.

```json
{"schema": "uzpainter/part-masks/1", "masks": [
  {"name": "tip", "on": ["horn*", "claw*"], "along": [0.55, 0.9],
   "break": {"by": 0.08, "across_cm": 0.2, "along_cm": 1.6}},
  {"name": "raw_skin", "on": ["body"], "near": [1.8, 0.4], "to": ["horn*", "claw*"],
   "break": {"by": 0.5, "cm": 0.9}},
  {"name": "worn_rim", "on": ["plate*"], "rim": [0.35, 0.05], "crease_deg": 40},
  {"name": "mottle", "on": ["body"], "noise": [0.46, 0.62], "grain": {"cm": 5.5, "octaves": 4}},
  {"name": "bruise", "on": ["body"], "near": [9, 2], "to": ["horn*"], "times": ["mottle"], "minus": ["raw_skin"]},
  {"name": "furrow", "on": ["body"], "relief": ["p24", "p3"], "size_cm": 5},
  {"name": "crevice", "on": ["body"], "map": [0.5, 0.06], "from": "AO",
   "speckle": {"cm": 0.6, "octaves": 2, "by": 0.7}},
  {"name": "vein", "on": ["body"], "veins": [1.6, 0.8],
   "tree": {"cm": 8.5, "thick_cm": [0.4, 1.6], "from": ["horn*"], "trunks_cm": 14}},
  {"name": "small_vessels", "on": ["body"], "cells": [0.2, 0.06], "net": {"cm": 5, "open": 0.3}},
  {"name": "iris", "on": ["eye*"], "around": [1.25, 1.15], "axis": [0, 0, 1]}
]}
```

A mask is one measure with two values, the one where it is 0 and the one where it is 1, in either order.
Between them it eases in and out; `"linear": true` makes it straight, and `"round": true` a quarter of a circle: steep
where it leaves the surface and flat at its top, which is what a height image of a vein or a cord needs.

| Measure | What it is |
|---|---|
| `along` | The way along a part: 0 at its root, 1 at its tip. Each connected piece of each part has its own. The root is its open rim. A closed piece starts where it is nearest to the rest of the mesh, and `root` names the parts to start from instead. A fork has a tip per prong |
| `near` | The distance to the parts or colours in `to`, in centimetres, straight through space |
| `rim` | The distance to the edge of what is in `on`, taken together: where its surface ends or another part begins. `crease_deg` adds the edges that turn by more than that |
| `noise` | The value of `grain`, from 0 to 1 around 0.5 |
| `relief` | How far the high stands out of itself smoothed over `size_cm`, in centimetres: above zero on a ridge, below in a furrow. A small size shows wrinkles, a large one the folds of the body. The smoothing is one implicit step of diffusion over the surface (cotangent weights, Pinkall and Polthier 1993), so it does not depend on how dense the triangles are |
| `map` | The baked map whose file name ends in the word `from` (`AO`, `Curvature`, `Thickness`; its red channel), from 0 to 1 |
| `cells` | The distance over the surface to the nearest border between irregular cells, in centimetres: cracks in a hide or a plate, small vessels under a skin. `net` describes the cells |
| `veins` | The distance to the middle of the nearest vein of a tree, in halves of its thickness there: 1 is its edge. So `[1.6, 0.8]` is the vein, `[1.25, 0]` with `round` its height, `[7, 0]` a halo round it. `tree` describes the tree |
| `around` | The distance from a line along `axis`, `[x, y, z]` in the file's axes, in centimetres: the iris, the pupil and the rings of an eye that looks that way. The line goes through `centre`, `[x, y, z]` in centimetres, or without it through the middle of the box of each connected piece |

An end of `relief`, `map` or `noise` may be a percentage in quotes: `"p5"` is the value that 5 % of what the mask
is on lies below. The report says in `between` which two values that gave. A measure that is the same everywhere
gives a mask of 0.

| Key | What it says |
|---|---|
| `on` | Where the mask is painted, 0 elsewhere: part names, with `*` for any text, or colours `#RRGGBB` of the ID map. Everywhere without it. `along`, `rim` and a grain that runs with the part need names |
| `grain` | The noise that `noise` measures: `cm`, the size of its largest patches, one number or `[x, y, z]` in the file's axes; or `across_cm` and `along_cm`, which follow each part whatever way it bends. With `folds_cm` as well, they follow the folds of the high of that size instead, and where it has none the grain is round. `octaves` (3), `seed` (0). `ridge` gives the thin lines where the noise crosses its middle, for veins, cords and cracks |
| `net` | For `cells`. `cm`, the mean size of a cell, one number or `[x, y, z]`: cells of `[1, 3, 1]` are three times as long up. `bend` (0.3), how far the borders wander, as a share of a cell. `open` (0), the share of the borders that is left out: a crack thins out to a point there and starts again. `seed` (0) |
| `tree` | For `veins`. `cm`, how close the ends of the veins are. `thick_cm`, the thickness of the thinnest and of the thickest. `from`, the parts or colours that the trunks start on, anywhere on `on` without it, and `trunks_cm`, how far apart the trunks are at the least (4 times `cm`); or `points`, a list of `[x, y, z]` in centimetres, for one trunk each. `thin` (1), how high the mask is on the thinnest vein, for a height image in which small veins are lower. `seed` (0). Masks with the same `on` and `tree` show the same tree, and it is grown once |
| `break` | A grain that moves the edge of another measure, by up to `by` in its own unit |
| `speckle` | A grain that breaks the whole way from 0 to 1 into spots, as many as the mask is high, for a transition that is not a soft fade. `by`, from 0 to 1 (1), says how much of it. Where the mask is 0 or 1 it stays so. On the skin of one creature a contact shadow, furrows and crests with a speckle of 0.6 cm kept 40 % more fine colour detail on the way into the shadow than its own masks without one, at the same lightness |
| `strength` | How high the mask is where its measure says 1 (1) |
| `times`, `minus` | Masks above this one in the list: it is multiplied by them, or cut by them |
| `or` | Masks above this one: the result is the largest of them and this one, also where `on` leaves this one out. So furrows of three sizes, or of regions with their own percentages, are one mask |

The way along is the shortest path over the surface, so a hooked claw is measured along its bend: fast
marching on the part's triangles, each divided until the part has some 20,000 (Kimmel and Sethian 1998).
A tree of veins is the shortest ways over the surface from its ends to the nearest trunk, over ground that noise makes
dear or cheap (Dijkstra 1959), so veins wander and join. Where they join, a vein is thicker: its thickness grows with
the power 0.44 of the ends it feeds, close to the cube root of Murray (1926). It runs over the parts in `on` and `from`
only, and over no gap: a piece of the surface that holds no trunk has no veins, and the report's `reached` says which share
of `on` has a way to one. A cell is what lies nearest to one of a set of places spread evenly over the surface
(Voronoi).

On the belly of an accepted creature, with the roots, the spacing and the thickness its own script had used, the tree
was 1,076 cm long against 1,079, the veins covered 6.6 % of it against 6.0 %, and a net 19.8 % against 19.9 %. The vein,
its height and its halo took 1.4 s together at 4096. `around` gave the iris and the pupil of its first eye to 0.0003
of the way from 0 to 1 on average.

Noise belongs to the place in space, not to the UV: it has no seams, and the same recipe gives the same image
on every machine. It is the same grain on both sides of a mirrored mesh only where the places are the same.

Texels are at their centres, rows from the top. `--padding` texels beyond every island repeat the nearest
texel of it.

`masks-report.json`, also on stdout, holds the SHA-256 of the recipe and, per mask: the share of the sheet's
texels it is on, and over those its mean, its maximum and the share over one half; for a mask that follows its
parts, each piece's length and number of tips; for `cells` their number on the whole sheet; for `veins` the trunks, the
ends, the length and the share `reached`. A mask that shows nothing has a maximum of 0: look there first.

The folder is what `sync_stack` takes as `masks_dir`, so a stack recipe names these masks as it names any other.

## 3. Painted maps on another UV

`transfer` writes every PNG file of the folder `--maps`, painted on the mesh `--from`, for the UVs of another
mesh: a level of detail unwrapped again, or the same mesh with a new unwrap. The two are in the same place and
the same pose. Files keep their names, channels and bits.

Each texel of the target takes what the source shows at the nearest point of its surface, among the triangles
that face the same way (a thin plate does not take the paint of its other side), up to `--within` centimetres;
without it, a fiftieth of the diagonal of the source.

Connected pieces are paired first. A piece of the target and one of the source are the same piece when their
boxes agree within 15 % of the diagonal and the mean distance between them, both ways, is at most 10 % of it;
the closest are paired first. A piece of the source that has a pair is seen by that pair alone. This keeps the
flatter eyeball of a simpler mesh from taking the paint of the socket under it. A piece of the source without a
pair is seen by every piece, and a piece of the target without one sees all of them, so a level of detail may
join pieces or leave some out.

Between the texels of the source it interpolates. When
the target's texels are larger, each is the mean of up to 8 x 8 samples.

What a file holds follows from the last word of its name:

| Name ends in | Kind | How it is moved |
|---|---|---|
| `BaseColor`, `Albedo`, `Diffuse`, `Emissive`, `Emission` | colour | averaged as light: its samples are sRGB |
| `Normal` | normal | turned from the tangent frame of the source to that of the target, MikkTSpace on both. `--normal-format` says whether its green points up (`opengl`) or down (`directx`), and there is no default |
| anything else | data | as it is |

The same mesh with the same UVs and size gives the same texels back, bit for bit.

`transfer-report.json` holds the texels of the target, how many found no source (`missed`, and in which
objects), how many pieces the target has and how many have a pair, the distances (median, 99th percentile, largest), the size of a texel on both sides in centimetres
and the SHA-256 of each file. A missed texel, like the padding, repeats the nearest texel that has one, up to
`--padding` texels; beyond them a colour is black and a normal straight.

Read `missed_objects` first, then `pieces`. Inside one connected piece, or where a piece has no pair, a level of
detail whose surface moved by more than the distance between two parts can take the paint of the wrong one: a
smaller `--within` turns that into a missed texel.

## 4. Several materials on one sheet

`merge` paints the maps of several materials into the one sheet of a merged mesh, so that the model costs the game one
material. The mesh and the plan come from another program; the plan, `uz/merge-plan/1`, is described in
[merge-materials](../../docs/analysis/merge-materials/README.md), and a name it does not have is refused.

Each texel is found through the old UV of its own triangle, not through the nearest surface as in `transfer`, so cloth
never takes the paint of the skin under it. Colours are averaged as light; normals are turned from the old tangent frame
to the new; a texel over several of its source is the mean of up to 16 x 16 samples. Factors are multiplied in. What a
source lacks is neutral: a normal straight up, occlusion 1, emissive black. An island copied at the same size gives the
same texels back.

`<dir>` gets `<name>_BaseColor.png`, `_Normal`, `_ORM`, `_Emissive` and `_DyeMask`, those that a source has, the same with
`_Far_` for the far set, and `merge-report.json`, also on stdout. With `--variant` the maps that differ go to
`<dir>/<variant>/`; its `hues` dye the paint as the catalogue does, by the table of the plan, and a hue that glows brings an
`_Emissive`. Nothing is written unless everything was painted. A refusal is one line on stderr,
`{"error": "<reason>"}`, with exit status 1.

Read in the report first `lost_detail`, the parts with fewer texels per centimetre than before (`keeps` is the share), and
then of each set `overlapping_texels` (islands with other paint on each other) and `unpainted_triangles` (too small to hold
the centre of a texel, and far from any that does).

## 5. The small patches of an ID map

`id-map` finds wrong labels before the paint. Small patches of a colour are mostly that: a strap labelled as buckle, a
speck of skin on a plate. The map given is only read.

A texel has the nearest colour of the legend, `{"layers": [{"material": "Skin", "rgb": [230, 150, 140]}, ...]}`. Without
`--legend` the colours are those the map shows, called `#rrggbb`. A patch is followed on the surface: over the UV seams,
never over the gap between two islands. It is small below `--smallest` square centimetres (2 when not given).

`<dir>` gets `id-map-report.json`, also on stdout, and `id-patches.png`, the map dimmed with a white frame round each small
patch. The report lists per colour its area, its patches and the small ones, the largest first and at most 200: the area,
the colour round it, a texel, and the place in metres with Z up and the front at -Y.

Any of these three, done in this order, also writes the repaired copy under the name of the map given:

1. `--boxes`: named places are labelled again. The file is `{"boxes": [{"name": "belt", "box": [x0, x1, y0, y1, z0, z1],
   "colours": ["Belt", "Buckle"]}]}`, in metres as above. In a box a texel of its colours takes the label of the nearest
   face of `--high` that looks the same way, up to 3 cm away, when that is one of its colours too. `--labels` is a NumPy
   list with a whole number per triangle of the high: the place of its colour in the legend, from 0.
2. `--fill`: small patches of the colours named take the one of these that touches them most, until none is left that
   touches one.
3. `--smooth`: near a border a texel takes the colour that weighs most round it, by a Gaussian of that many centimetres,
   inside its own UV island. It is at most 16 texels wide.

The padding of the map follows the texel nearest to it. In the report, `repair` has what each step changed and the area of
each colour before and after.

Compared with two maps of 4096 that were repaired by scripts of their own, on the texels the islands cover:

- **Abyssal Colossus** (`--smallest 6000 --fill Plate,Skin,Flesh --smooth 1.72`): 99.97 % agree, 2,599 of 9,153,247 do
  not. The scripts changed 65,371 texels; 64,231 of them have the same colour here. Of the rest, 2,399 lie within 3 texels
  of a border, which the script smoothed by a width in texels, the same on every island. The other 200 are at the rim of
  an island: the script gave them another colour, here they keep theirs, as over the seam they belong to a large patch.
- **Abyssal Glutton** (six boxes, `--smooth 0.426`): 99.91 % agree, 8,623 of 9,289,628 do not; inside the boxes 99.72 %,
  and 93.49 % before the repair. The corrected labels of its high were not kept, so they were read back from the repaired
  map: this proves how labels reach the map, not the labels. Of the rest, 8,406 texels lie within 3 texels of a border.
