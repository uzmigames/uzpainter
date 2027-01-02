# Paint plans: a creature painted from one file

A paint plan is one JSON file with the whole paint of a texture set: the mesh, the baked maps, the regions by the
colour of the ID map, and the layers and masks of each. One command makes the project from it and exports its maps.

```
UzPainter.exe paint gnawer.json --out Gnawer.uzp --maps maps
UzPainter.exe paint gnawer.json --out Gnawer.uzp --only "Skin,Horn" --maps look --size 1024
```

- The first call makes `Gnawer.uzp`. When the file exists, the same call repaints it.
- `--only` paints the named regions and glows and leaves the others. The files of the others are not read, so a plan
  can name swatches that do not exist yet.
- `--maps` exports the maps to a folder; `--size` makes them smaller than the plan's, for a quick look, and `--normal`
  gives the Normal map in `opengl` or `directx`, whatever the plan's.

The plan and every file it needs are read and checked first, and one message names everything that is wrong. Painting
is one transaction: the project is changed whole or not at all. The report goes to the standard output as JSON. Exit
status: 0 done, 1 failed, 2 usage error.

The project uses the production profile `uzp-production-1` (`src/evaluator/PRODUCTION.md`).

The command has no guard of its own against painting a model that is not ready. A pipeline that has such a guard, as
Assets3D does, calls it before this command.

## 1. The file

```json
{
  "schema": "uzpainter/paint/1",
  "name": "Gnawer",
  "mesh": "../export/Gnawer_Low.fbx",
  "size": 4096,
  "mesh_maps": {"ID": "../maps/Gnawer_ID.png", "AO": "../maps/Gnawer_AO.png", "Normal": "../maps/Gnawer_Normal.png"},
  "swatches": "swatches",
  "masks": "work",
  "ids": {"skin": [255, 0, 0], "horn": "#0000FF"},
  "base": {"color": [62, 46, 44], "rough": 0.7},
  "regions": [
    {"name": "Skin", "id": "skin", "layers": [
      {"type": "swatch", "label": "Flesh", "swatch": "flesh", "tile_cm": 24, "rot": 15},
      {"type": "fill", "label": "Blood", "color": [120, 20, 24], "rough": 0.25, "op": 0.8,
       "mask": {"type": "grunge", "name": "grunge_leaks", "tiling": 3, "levels": [0.4, 0.7]}},
      {"type": "relief", "label": "Veins", "map": "H_veins.png", "op": 0.4}
    ]}
  ],
  "glow": [{"name": "Ember", "emissive": "#FF6010", "mask": "M_ember.png", "op": 0.9}]
}
```

Paths are relative to the plan; `map`, mask images and the ones of an `image` layer are in the `masks` folder. A colour
is `"#RRGGBB"` or three sRGB codes from 0 to 255. An unknown key is an error; `comment` is allowed in the plan, a region,
a layer and a glow.

| Key | Meaning | Default |
|---|---|---|
| `mesh` | the low poly | needed |
| `mesh_maps` | the baked maps by usage: `ID`, `AO`, `Normal`, `WorldSpaceNormal`, `Position`, `Curvature`, `Thickness` | `ID` and `AO` are needed |
| `height` | the Height map, section 4: `baked` and `baked_cm`, `painted_cm` | no Height map |
| `texture_set` | its name, when the mesh has several | the only one |
| `size` | side of the maps, a power of two from 128 to 8192 | 4096 |
| `normal_format` | `opengl` or `directx` | `opengl` |
| `extent_cm` | the longest side of the model in centimetres, which `tile_cm` is measured against | measured on the mesh |
| `ids` | names for the colours of the ID map | |
| `tolerance` | how far from its colour a texel of the ID map may be, 0 to 1 | 0.05 |
| `base` | `color`, `rough`, `metal`, `emissive`, `opacity` under every region | grey, 0.7, 0, black, none |
| `marks` | single marks laid at a point of the model, section 9 | none |
| `marks_library` | the library of the marks | `assets/marks/library.json` beside the program |
| `stamps` | pictures of heights laid at a point of the model, by name, for the layers to use, section 10 | none |
| `alphas` | the library of those pictures, a folder | `assets/alphas` beside the program |
| `over` | the common plan this one changes, section 7 | none |

Give `extent_cm` when the mesh has no trusted unit: an OBJ has none, and one written in metres measures 100 times
smaller.

`regions` and their `layers` go from bottom to top. A region is a group whose mask is its `id`, a name of `ids` or a
colour. `reference_piece` is allowed in it and not used. Every region and glow has its own name.

A region or a glow with `"apart": true` is painted and not shown: the maps are the ones of the plain base, and with
`--maps` it comes as files of its own, section 8. Such a region may leave out its `id` and then lies on the whole sheet.

## 2. Layers

Every layer has a `type`, a `label` and, when wanted, `op` (opacity, 1), `mask` and `channels`. The channels are
`BaseColor`, `Roughness`, `Metallic`, `Height`, `Emissive` and `Opacity`; the list says which of the values given count.

| Type | What it paints |
|---|---|
| `swatch` | `<swatch>_tile.png`, `_rough.png` and `_height.png` of the `swatches` folder, one tile every `tile_cm` centimetres, turned `rot` degrees, laid on the three planes. Metallic is 0. `height_op` (0.3) is the opacity of the height, `base_darken` a colour in place of the tile image, `"emissive": true` lights it with the tile image. `tone`, `rough` and `detail`: below |
| `fill` | `color`, `rough`, `metal`, `emissive`, `opacity`: the ones given. `smooth` (0 to 1) takes the painted relief under it away, for metal on cloth; the baked Normal stays |
| `relief` | the image `map` in the UV, added to the height; or a `stamp`, section 10 |
| `image` | `color`, `rough`, `metal`, `height`, `emissive`: images in the UV, for example views projected onto the model; the ones given |

**The tone of a material.** A swatch brings its own colour and roughness, seldom the ones of the concept. Give it theirs
with `tone` (a colour) and `rough` (0 to 1): the average of the tile image and of the roughness image becomes that value,
and every pore, fibre and stain stays, as strong as it was. `detail` (1, from 0 to 4) makes that variation weaker or
stronger, also without a `tone`. The images are changed before they are imported, at 16 bits; the files stay as they are.

A `fill` over the whole region gives the tone too, but it covers the material: at `op` 0.88 only 12 % of it is left, and
the surface looks painted instead of real. Keep such fills for a thin veil. `material_left` in the report (section 6) says
how much each region still shows.

| Mask | What it is |
|---|---|
| `{"type": "map", "name": "M_rim.png"}` | an image in the UV |
| `{"type": "smart_mask", "name": "Dirt Cavities"}` | UzPainter's own mask of that name |
| `{"type": "grunge", "name": "grunge_leaks", "tiling": 4}` | UzPainter's own grunge, with `params` when wanted |
| `{"type": "stamp", "name": "Sun", "mm": [0.1, 0.5]}` | a stamp between two heights, section 10 |

The smart mask and the grunge take `"levels": [in_min, in_max, gamma]`.

A `glow` adds its light to the emissive colour above all regions, where its mask image is white.

**Opacity.** The project has an opacity channel only when the plan gives an `opacity`, 0 to 1. For hair cards, wings or
torn cloth: `"opacity": 0` in `base` and a fill of `"opacity": 1` whose mask is the image of the cards. A texel no layer
writes is opaque.

The ID map ends hard where a strand ends, and the mask of the cards fades over the next texel or two. A fill of opacity
inside the regions of the strands therefore loses that soft edge. Give the colour of the ground a region of its own with
the same opacity fill. On the first real sheet of hair this gave back 4 % of the coverage, and every texel then lay
within 1 code of the source mask. Keep the `color` of `base` close to the roots of the hair: it is what lies under the
soft edge, and a grey one shows as a rim.

## 3. Repainting

A region is found by its name. Its group is replaced where it stands, so the order of the project stays; a new region
goes above the ones before it in the plan. The mesh maps that changed and the size are updated. A root layer the plan
does not name stays as it is, and the report lists it in `kept`: a region renamed in the plan leaves its old group
there.

With `--maps`, the report says in `changed` what the paint changed: each map against the newest earlier one of the same
size and normal format in that folder, which its `generations` keep (section 5 has the fields). In a repaint of one region:

- `BaseColor`, `ORM` and `Emissive` change inside it only.
- `Normal` is a slope and reads the texels next to it, so it also changes one texel around the region.
- Inside the region, `Normal` can change by 1 code far from the layer that was added or taken away: the height is stored
  in 16 bits after every layer, also where the layer's mask is black. `over_2` leaves those texels out.

The plan must fit the project: the same mesh file, the same normal format and the production profile. After a new
export of the mesh, paint a new project.

## 4. The maps

8-bit PNG, padded over the whole tile, without dithering, `<texture set>_<map>.png`:

| Map | Channels |
|---|---|
| `BaseColor` | sRGB |
| `Normal` | in the plan's `normal_format`, or the one `--normal` asks, with the mesh normal and the height |
| `ORM` | ambient occlusion, roughness, metallic |
| `AO` | the baked ambient occlusion |
| `Emissive` | sRGB |
| `Opacity` | grey; no file when the texture set has no opacity channel |

The two formats of `Normal` differ in the green alone, which is inverted: the two codes add up to 255, or to 254 where both were
rounded down, as on a flat texel (127 in both).

With `height` in the plan there is also `<texture set>_Height.png`, one channel of 16 bits: the baked height and the painted one, one over
the other. 1 is the outermost point and 0 the deepest.

```json
"height": {"baked": "../maps/Gnawer_Height.png", "baked_cm": 2, "painted_cm": 0.4}
```

`baked_cm` is the `depth_cm` of the bake report (`src/bake/BAKE.md` §4), and `painted_cm` what the painted height is worth from black to
white. Either may be left out. `height.depth_cm` in the report is the depth of the sum, always `baked_cm` and `painted_cm` together, so that
the sets of one model agree at their borders. `cook-uzengine --height-cm` and the `height_cm` of `detail` take it. The painted height alone
lies beside it as `<texture set>_PaintedHeight.png`.

The folder also keeps the publication they were copied from, with its receipt (`src/export/EXPORT.md`).

## 5. Updating a finished paint

A project keeps the version of each of UzPainter's own masks it was painted with (`src/evaluator/PRODUCTION.md` §2), so a newer
program exports it as it was. The export receipt names the version of every mask, and says when another has replaced it.

```sh
UzPainter.exe update Gnawer.uzp --out Gnawer-2.uzp --maps new-maps --against maps --names names.json
```

It writes `Gnawer-2.uzp`, a copy with every own mask at its current version and nothing else changed. The project given is only
read, and a file that exists is refused. The project may come from anywhere: a plan, the Python API or a script.

| Option | Meaning | Default |
|---|---|---|
| `--maps` | exports the maps of section 4 of every texture set | no export |
| `--size` | their side | the size of the texture set |
| `--normal` | the format of their Normal map, `opengl` or `directx`; compare maps of the same one | the project's |
| `--against` | a folder of maps with the same names and size, to compare the new ones with | |
| `--names` | the regions by colour, as `review` takes them (`src/review/REVIEW.md` §1) | each colour of the ID map |

The report has `schema` (`uzpainter/update-report/1`), `project`, `updated`, a list of `{layer, uid, from, to}`, and `maps`. With
`--against`, `changed` has per file the share of its texels that `changed`, and per region that share, `over_2`, the share that changed by
more than 2 codes of 255, and the `mean` and `most` difference in codes. Only the UV islands count for a region: the export
fills the texels between them with the nearest island, whatever the ID map says there. `elsewhere` is those texels and the
ones of no region. When every mask is current, `updated` is empty, `project` is null
and no file is written.

The command has no guard of its own either: a pipeline that has one calls it first.

## 6. The report of `paint`

`schema` (`uzpainter/paint-report/1`), `project`, `created`, `painted` (names), `layers` (how many were made), `kept`,
`material_left` (by region, the share from 0 to 1 of its swatches' `BaseColor` and `Roughness` that the layers without a
mask leave visible, in the places no mask reaches; regions without a swatch are not listed),
and with `--maps`, `maps`: `folder`, `generation`, `size` and `files`, `changed` (section 3) when the folder had maps of
that size, and `apart` (section 8) when the plan paints something apart.

## 7. One plan for several bodies

Bodies that share a UV sheet share a plan. What is different in one of them goes in a small plan over the common one:

```json
{
  "schema": "uzpainter/paint/1",
  "over": "../human/human.json",
  "name": "Elf",
  "mesh": "Elf_Low.fbx",
  "mesh_maps": {"AO": "maps/Elf_AO.png", "Normal": "maps/Elf_Normal.png"},
  "base": {"color": "#C9A58E"},
  "regions": [{"name": "Skin", "layers": [{"label": "Blush", "color": "#B8746A"}]}]
}
```

- `mesh_maps`, `ids` and `base` change key by key: the ID map above stays the common one.
- A region or glow of the same `name`, and in a region a layer of the same `label`, changes key by key too. One with a name
  the common plan does not have is new and goes above the others. To take a layer out, give it `"op": 0`.
- `stamps` change one by one: one given anew takes the place of the common one of its name.
- Any other key takes the place of the common one.
- The paths of each plan are relative to its own folder. `swatches` and `masks` stay the folders of the common plan until
  the small one gives its own, which then hold every image of them.
- The common plan is a plan of its own and cannot be over another.

## 8. The maps of a project, and a layer apart

```sh
UzPainter.exe maps Human.uzp --out unreal --normal directx
UzPainter.exe maps Human.uzp --out marks --layer "Scar,War paint" --size 2048
```

The first exports the maps of section 4 of a project that is only read; `--size`, `--normal` and `--texture-set` are
optional. The second exports root layers alone, for a scar, a tattoo or dirt laid over a plain base by the game or by a
later step. It takes a layer that is hidden in the project, so the base can stay plain. `paint` writes the same files
in the folder `apart` of `--maps` for what the plan marks `"apart": true`.

Each layer gives `<texture set>_<layer>_<map>.png`, 8-bit RGBA, for what it paints of `BaseColor`, `Roughness`,
`Metallic`, `Emissive`, `Opacity` and `Normal`. No other file is written.

- **Alpha** is how much the layer covers there, with its masks and opacities; the base shows through the rest.
- **The colour is the layer's own**, not mixed with the base, and continues past its edge, so no dark rim appears when a
  mip or a filter reads there. Lay it over the base in linear light: `base (1 - alpha) + colour alpha`.
- **`Normal` is the whole relief of the layer** on a flat surface: its height already fades with the masks. Combine it with
  the normal of the base (a detail normal, as `RNM` or `BlendAngleCorrectedNormals` do) and do not fade it by its alpha
  a second time.
- `blend` in the report lists the layers that mix with what is under them, `{layer, channel, mode}`: a glow adds
  (`LinearDodge`), a stain may multiply. The file holds their own colour, so whoever lays it down has to use that mode.

## 9. Marks

A mark is one picture (a scar, make-up, stubble) laid at a point of the model, over the paint of all regions:

```json
"marks": [
  {"label": "Brow scar", "mark": "scar-old", "at": [0.031, 1.712, 0.094], "size": 60, "turn": 35, "both": true}
]
```

| Key | Meaning | Default |
|---|---|---|
| `label`, `at` | its name; the point in metres, in the axes of the mesh file (after `extent_cm`), 10 mm from the mesh at most | needed |
| `mark` | a name of the library, or with a slash (`./scar`) the start of its files in `masks` | needed |
| `size` | the width of the picture in millimetres | that of the library; needed for files |
| `up` | where the top of the picture points; not along the normal of the surface | `[0, 1, 0]` |
| `turn` | degrees, counter-clockwise seen from outside | 0 |
| `depth`, `strength` | 0 to 4 for the relief; 0 to 1 for all the rest | 1 |
| `reach` | how far from the plane of the mark it still prints, in millimetres | 12 |
| `flip`, `both` | left and right change places; a mirrored second one at -x | false |

The files, one or more, all of one size: `<mark>_colour.png` (the change in CIELAB, 128 + 2 per unit; the amount in the alpha),
`_skin.png` (red: change of the roughness, 128 + 255 per 1; green: how much of the skin's own fine relief stays; blue: small shadows, which
only make it rougher; it needs the colour file) and `_relief.png` (16-bit grey, 32768 + micrometres). A library is
`{"schema": "uz/mark-library/1", "marks": {"<name>": {"size_mm": 60, "colour": {"file": ..., "sha256": ...}, "skin": ..., "relief": ...}}}`.

The library of the program, `assets/marks`, is drawn by our own code (`tools/images/marks_library.py`):
`scar-fresh`, `scar-healing`, `scar-old`, `scar-raised`, `scar-sunken`, `scar-stitched-healing`, `scar-stitched-old`, `claw-healing`,
`claw-old`, `mole-flat`, `mole-raised`, `pimple`, `scratch`, `bruise`, `eye-shadow`, `eye-line`,
`lip-colour`, `blush`, `war-paint-red`, `war-paint-white`, `war-paint-black`, `handprint`, `stubble`, `brow`.
On a real body none of them has been judged yet.

- Only the surface that hangs together with the point, faces the same way and lies within `reach` is printed. A cut of the UV does not show.
  Parts that share their UV share the mark.
- They become one layer, `Marks`, above the regions, and the base gets the height 0 for their relief to be added to. It holds a picture of the paint under it, so every repaint lays it again, with `--only` too.
  An empty list removes it; a plan without the key leaves it as it is, and it then shows the old paint.
- A mark that cannot be laid is said with the others, and the project stays as it was. The report lists each with its `texels`.

## 10. Stamps

An alpha is a grey picture of heights with a true size: a rivet, a buckle, an emblem, a cut, a stretch of seam. `stamps` lays one at a
point of the model, many times over a region (a cloth, a field of scales, a row of studs, dents here and there), or along a line: a
seam, a cord, a chain, a weld, or as the tip of a brush. The layers of a region use it, as often as they want, as a mask for the material and as relief.

```json
"stamps": {
  "Sun": {"alpha": "Sun_Two_Rays", "at": [-0.05, 1.475, -0.213], "size": 1.8, "depth": 0.6}
},
"regions": [{"name": "Wool", "id": "wool", "layers": [
  {"type": "swatch", "label": "Weave", "swatch": "wool", "tile_cm": 6},
  {"type": "fill", "label": "Bronze", "color": "#8A5A34", "rough": 0.38, "metal": 1, "smooth": 1,
   "mask": {"type": "stamp", "name": "Sun", "mm": [0.1, 0.5]}},
  {"type": "relief", "label": "Sun relief", "stamp": "Sun"}
]}]
```

| Key | Meaning | Default |
|---|---|---|
| `alpha` | a name of the library (`Rivet`, or `Metal/Rivet` with its kind), or with `./` a picture in `masks` | needed |
| `at` | the point in metres, in the axes of the mesh file (after `extent_cm`), 10 mm from the mesh at most | this, `repeat`, `scatter`, `along` or `strokes` |
| `up` | where the top of the picture points; not along the normal of the surface | `[0, 1, 0]` |
| `turn` | degrees, counter-clockwise seen from outside | 0 |
| `size` | times the true size, the height too | 1 |
| `depth` | times the height alone, -10 to 10; below 0 what stood out goes in | 1 |
| `bend` | with `at` and `along`: no print where the surface faces this many degrees away from where it does at the point or the line, 10 to 180 (180: no limit) | 80 |
| `flip`, `both` | with `at` and `along`: left and right change places; a mirrored second one at -x | false |
| `width_mm`, `length_mm`, `heights_mm` | for a picture of your own: its size, and the millimetres of its black and its white, `[0, 1.2]` | the first and the last are needed, `length_mm` follows the picture |

**The mask** is 0 where the height is the first of `mm` and 1 where it is the second, in millimetres as laid, with `size` and `depth`.
`[0.1, 0.5]` takes what stands out, `[0, -0.3]` the holes. Without `mm` it goes from the black of the picture to its white.

**The relief** is as high as the alpha says, in `Normal` and in the `Height` of section 4, on top of the relief below it. A height map
holds 1 % of a side of the sheet: 8 mm where 4096 texels are 0.8 m. A deeper one is refused, and `depth` lowers it. A sheet
with few texels per millimetre softens a small alpha: the report gives `texel_mm`, and a detail needs three or four of them.

- The picture follows the surface. It is unrolled from the point outwards, so it is not stretched round a sleeve or a belt, and
  little on a ball. A cut of the UV does not show, and a part near by that does not hang together with the point is left out.
- Where the two of `both` lie on each other, the one that stands out farther shows. Two stamps of different names are two reliefs, added.
- A library is a folder `<Kind>/<Name>` with `height.png`, grey of 8 or 16 bits, its alpha channel the outline, and `alpha.json`:
  `width_mm`, `length_mm`, `low_mm` and `high_mm`, the millimetres of black and white, and `tiles`, `both` when it goes on over its own
  edges. Other keys are ignored. It is the format of UzMesh.
- A stamp that cannot be laid is said with the others, and nothing is written. The report lists each in `stamps` with the SHA-256
  of its picture, its `texels` and the largest `texel_mm`.

### The library of alphas

The program brings 199 alphas in `assets/alphas`: cloth and leather (`Cloth`), seams, braids, chains, ropes, welds and borders
(`Bands`), buckles, rivets and screws (`Metal`), cracks, cuts and dents (`Damage`), `Scales`, `Skin`, `Ornament`, `Nature`, `Wood` and the
tips of brushes (`Brush_Tips`). Each has a name, its true size and what it is for; `docs/alphas/README.md` shows them all.

```
UzPainter.exe alphas                                   every alpha, as JSON
UzPainter.exe alphas chain --sheet chains.png          those with "chain" in name, kind or use, and a picture of them
UzPainter.exe alphas --library <dir>                   another library, as `alphas` of a plan names it
```

`tiles` says how it may be laid: `both` with `repeat`, `along` along a line, and any of them at a point or with `scatter`.

### All over a region

```json
"stamps": {
  "Wool": {"alpha": "Herringbone", "repeat": {}},
  "Studs": {"alpha": "Stud_Pyramid", "size": 0.5, "repeat": {"step_mm": [16, 40]}},
  "Dents": {"alpha": "Dent_Ball", "size": 0.35, "scatter": {"apart_mm": 22, "vary": {"size": 0.5, "turn": 180}}}
}
```

Such a stamp fills the region of the layer that uses it. Use it in several regions and each is filled on its own.

| Key of `repeat` | Meaning | Default |
|---|---|---|
| `step_mm` | from one to the next, `[across, up]`, for single ones in a grid | the picture goes on over its own edges, which its `tiles` must allow; of the other keys only `even_cm` is then taken |
| `shift` | moves every second row by this part of a step, as bricks lie | 0 |
| `whole` | leaves out those that the border of the region cuts | false |
| `even_cm` | folds and dents of the mesh smaller than this do not bend the pattern, 0 to 1000. More gives straighter threads and more `stretch` in the folds; 0 keeps every triangle as near to its true size as it can | 8 |

`scatter` has `apart_mm`, the least distance between two, and lays as many as find room. Both take:

| Key | Meaning | Default |
|---|---|---|
| `vary` | how much one differs from the next: `size` and `depth` (0.2: 0.8 to 1.2 times), `turn` in degrees each way, and for a grid `place_mm` | none |
| `amount` | the share of the places that have one, 0 to 1 | 1 |
| `overlap` | where two lie on each other: the `higher` one, the `sum`, or the `later` one, to the right and above | `higher` |
| `seed` | another number gives other ones, the same number the same | 1 |

`alpha` may then be several with their shares, `{"Rivet": 3, "Rivet_Square": 1}`; a picture that repeats is one alone.

- **The size is true everywhere**, whatever room a part has on the sheet. The islands of the UV serve as the panels of a garment: each
  is laid flat in centimetres, and `up` is upwards in it. Where two islands fit at their cut the pattern goes on; where they do not, it
  breaks as at a seam, which is a good place for a seam of thread. `seams_cm` in the report says how much of that there is, and `stretch`
  how much the panels are stretched (1 is none; 90 % of the region has less). A UV with its cuts where few look keeps the breaks there too.
- A low mesh is full of small folds, and a cloth that followed each triangle would zigzag. It is laid on the surface without the
  folds smaller than `even_cm`, and its threads curve from one triangle to the next. The outline of the model stays as the mesh has it.
- In a grid the steps are counted from the middle of the largest panel.
- **The cloths of the program**, in `assets/alphas/Cloth`, are drawn by our own code (`tools/images/cloth_alphas.py`): `Plain_Weave`,
  `Twill`, `Herringbone`, `Basket_Weave`, `Satin`, `Knitted_Wool`, `Chain_Mail` and `Quilted_Diamonds`. Give the threads and the gaps between them
  a colour each with two fills and two masks.

### Along a line

```json
"stamps": {
  "Seam": {"alpha": "Saddle_Stitch", "size": 0.4, "along": {"points": [[0.1, 1.0, 0.1], [0.12, 0.8, 0.1], [0.11, 0.6, 0.12]]}},
  "Piping": {"profile": {"shape": "round", "width_mm": 5, "height_mm": 2}, "along": {"file": "lines/hem.json", "closed": true}},
  "Rivets": {"alpha": "Rivet", "size": 0.5, "along": {"points": [[0.2, 1, 0.1], [0.2, 0.9, 0.1]], "step_mm": 12}}
}
```

Such a stamp follows the surface from point to point. It has an `alpha`, whose top points along the line, or a `profile`, which is the
same all the way.

| Key of `along` | Meaning | Default |
|---|---|---|
| `points` | the points in metres, in the axes of the mesh file, `[x, y, z]`, or `[x, y, z, w]` where the line is `w` times as wide and high, 0 to 100; or a list of such lists: several lines | this or `file` |
| `file` | a JSON file beside the plan with such a list, or an object with it in `points` | |
| `closed` | goes back from the last point to the first | false |
| `corner` | a point where the line turns by more degrees than this is a sharp corner, where the two sides meet as in a picture frame; at the others the line is a curve | 60 |
| `step_mm` | from one picture to the next; a picture that does not go on over its own ends needs it | each begins where the last one ends |
| `taper_mm` | over this length an open end grows from nothing to its width and height | 0 |
| `fade_mm` | over this length an open end comes out of the surface, as wide as the rest | 0 |
| `reach_mm` | from a point to the mesh at most | 10 |
| `overlap` | where two lines cross, or one crosses itself: the `later` one, the `higher` or the `sum` | `later` |

| Key of `profile` | Meaning |
|---|---|
| `shape` | `round`, half of an ellipse, for a cord or a piping; `smooth`, which runs out on both sides, for a weld or a crease; `flat`, for a band or a painted line; `sharp`, a ridge |
| `width_mm`, `height_mm` | its size; a height below 0 is a groove |
| `edge_mm` | of `flat`: how wide its slopes are, 0 without it |

- The cuts of the UV do not break a line. The back of a thin plate and a part near by that does not hang together with the line stay clean.
- There are as many pictures as fit between two ends or corners, each a little longer or shorter than its true length, so none is cut.
- Between two points the line takes the nearest surface. Where that leaps, as over a gap, the plan is refused: put points on the way.
- Without `mm` the mask of a profile is all of it but its very edge.
- The report gives `lines`, `length_cm` and, for an `alpha`, how many pictures were `placed`.

### With a brush

```json
"stamps": {
  "Glaze": {"alpha": "Tip_Bristle_Dry", "size": 0.8, "strokes": {"points": [[[0.1, 1, 0.1, 0.4], [0.12, 0.9, 0.1, 1], [0.1, 0.8, 0.12, 0.2]]], "flow": 0.3}},
  "Hatch": {"alpha": "Tip_Round_Soft", "size": 0.1, "strokes": {"fill": {"apart_mm": 2, "length_mm": 18, "way": [0, -1, 0], "wander": 12}, "most": 0.6}}
},
"layers": [
  {"type": "fill", "label": "Cool", "color": "#4B6A78", "mask": {"type": "stamp", "name": "Hatch", "chance": [0, 1]}},
  {"type": "fill", "label": "Warm", "color": "#9A5A3C", "mask": {"type": "stamp", "name": "Hatch", "chance": [1, 0]}}
]
```

The `alpha` is the tip: its white gives all its paint, and black, or what is not above the surface, gives none. It is printed again and again along the stroke, its top ahead,
and the paint of a place builds up, from print to print and from stroke to stroke. The tips of the library begin with `Tip_`, and every
other alpha is one too. Strokes are laid on the surface and not on the sheet, in the order of the list.

| Key of `strokes` | Meaning | Default |
|---|---|---|
| `points`, `file` | as of `along`; the fourth number is the pressure, 1 without it | one of these or `fill` |
| `erase` | strokes like `points` that take paint away, after all others | none |
| `every` | from one print to the next, in lengths of the tip | 0.15 |
| `flow` | the paint of one print, 0 to 1 | 0.5 |
| `most` | the paint of a whole stroke, 0 to 1 | 1 |
| `pressure` | how much it changes the `size` and the `flow`, 0 to 1 each | `{"size": 1, "flow": 0}` |
| `vary` | by chance from print to print: `size` and `flow` (0.2: 0.8 to 1.2 times), `turn` in degrees, `place_mm` to the sides; and `length`, of the strokes of `fill` | none |
| `taper_mm`, `fade_mm` | over this length the ends grow from nothing, or come out of the surface | 0 |
| `height_mm` | how thick the whole paint is, for a layer `relief`; below 0 it is scratched in | 0.2 |
| `reach_mm`, `seed` | from a point to the mesh at most; other numbers by chance | 10, 1 |

| Key of `fill` | Meaning | Default |
|---|---|---|
| `apart_mm`, `length_mm` | from the middle of one stroke to the next, and how long each is | needed |
| `way` | where the strokes go, as it lies on the surface | `[0, -1, 0]` |
| `turn`, `wander` | degrees from `way`, and by chance to each side | 0 |
| `amount` | the share of the places that have a stroke | 1 |

- `turn` beside `alpha` turns the tip, and `size` is that of the tip. `up` and `depth` are not for strokes.
- `chance` of a mask tells strokes apart: each has a number of its own from 0 to 1, and the mask is 0 at the first of the two and
  1 at the second. Two fills with `[0, 1]` and `[1, 0]` give every stroke its own mixture of two colours.
- `fill` begins in the region of its layer, as `scatter`, and the region cuts what goes beyond it. Where the surface has no room for a
  stroke there is none.
- The report gives `strokes`, `length_cm` and the prints that were `placed`. The same seed gives the same strokes.
