# The review of a paint

`review_paint` reads the open project and, when asked, a folder of exported maps, and writes two files:
`paint-review.json` and `paint-review.png`. It answers four questions that a render does not: what each material
came out as in numbers, whether those numbers are the ones of an accepted paint, which layers the ones above them
hide, and what every mask looks like. It changes nothing in the project.

## 1. In

```python
import uzpainter_native
report = uzpainter_native.diagnostics.review_paint(
    "review", maps="maps", names={"Plate": "#A02830", "Skin": "#38B048"}, id_map="Body_ID.png",
    accepted=None, stack=None, layers=True)
```

MCP: `paint_review {path, maps?, names?, id_map?, accepted?, texture_set?, stack?, layers?}`. Without Python or a server, on a saved project:

```
UzPainter.exe review Creature.uzp --out review --maps maps --names names.json [--id-map Body_ID.png]
              [--accepted ranges.json] [--texture-set Body] [--layers off]
```

- `maps`: the folder of the exported PNG files. The last word of a name says what the file holds: `BaseColor`,
  `ORM` (or `OcclusionRoughnessMetallic`), `Roughness`, `Metallic`, `Emissive`, `Opacity`, `Normal`. Any other file
  is on the sheet and is not measured.
- `id_map`: the ID map as a PNG. Without it, the ID mesh map of the texture set.
- `names`: the regions by colour (`--names` is a JSON file of them). Without them, each colour of the ID map that has at least one texel in 5,000 is
  a region, except black.

## 2. Regions

A colour within 30 codes of a region's, summed over the three channels, belongs to it. A map of another size than
the ID map reads the texel of the ID map under each of its own. Only the texels of the UV islands are measured: the export
fills the others with the nearest island, whatever the ID map says there. `detail` counts both. Per region, in codes from 0 to 1:

| Field | What it is |
|---|---|
| `texels`, `share` | its size in the ID map, and as a part of the whole sheet |
| `colour` | the median of each channel of the base colour, `#RRGGBB` |
| `value` | the largest channel of the base colour as stored: the 5th, 50th and 95th percentile |
| `saturation` | (largest - smallest) / largest: the 50th and 90th |
| `roughness` | the 10th, 50th and 90th; the gloss is 1 less the roughness |
| `wet` | the share of texels with a roughness of at most 0.25 |
| `metallic` | the 50th and 99th |
| `glow` | the share of texels whose emissive is over 8 codes of 255, and the 99th percentile of the emissive |
| `cut_out` | the share of texels whose opacity is at most a half |
| `detail` | how strong the fine changes are, section 3 |

## 3. Detail

A paint can have the right colour and the right gloss and still look flat. `detail` says how much changes from texel to
texel: the root of the mean square of what lies between two Gaussian blurs of the map. Its four bands lie between blurs
of 0 and 1, 1 and 3, 3 and 9, and 9 and 27 texels (sigma), the finest first.

| Field | What it is |
|---|---|
| `texels` | how many were counted: the ones 8 texels or more inside the region, so that the colour next to it is not taken for detail |
| `lightness` | the bands of the lightness L* of the base colour, 0 to 100 |
| `roughness` | those of the roughness, in hundredths |
| `normal` | those of the slope of the normal map, in hundredths |
| `texel_cm` | the side of a texel on the surface of this region, in centimetres |
| `cm` | the same three measures between blurs of 0 and 0.1, 0.1 and 0.3, 0.3 and 1, and 1 and 3 centimetres |
| `whole` | only where less than half of the region was counted: the two finest bands over all of its texels, each blur reading only the region's own |

- Compare two creatures by `cm`: a texel of a large one covers more of its skin. The blurs use the mean size of a texel
  over the whole texture set. The unit is the mesh file's; an OBJ has none, and one of its units counts as a centimetre.
- A band is null when it is finer than half a texel, or when its blur reaches over the whole map.
- Judge a claw, a nail or an eyelid by `whole`: the middle of a narrow region says little about it.
- `texels` and the four bands are those of the measure the first creatures were judged with, so its numbers still count.

## 4. Accepted ranges

`accepted` holds what an accepted paint measured, by material (`--accepted` is a JSON file of it):

```json
{
  "schema": "uzpainter/paint-ranges/1",
  "regions": {"Skin": "flesh", "Belly": "flesh"},
  "materials": {"flesh": {"roughness.p50": [0.28, 0.36], "wet": [0.05, 1], "detail.lightness.0": [1.4, 2.6]}}
}
```

- A number is named by its place in the region's entry, with dots; `detail.lightness.0` is the finest band.
- `regions` gives the material of a region. One without an entry takes the material of its own name, or none.
- `outside` in the report lists `{region, what, value, accepted}` for each number outside its range. A number the region
  does not have is listed too, with a null value: a missing map is not a pass.
- The sheet has a picture of each such region, alone, with its first number and range, and how many more there are.

## 5. Layers

The visible layers that paint, top first, each with the groups around it. A layer's mask is the one the compositor
uses, times those of its groups. Only the texels of the UV islands count.

- `share`: the mean of the mask over the islands.
- `channels`: per channel, how much of the mask nothing above hides. A layer above hides by its mask times its
  opacity and those of its groups, on the channels it paints, when it blends with `Normal` or `Replace`. Any other
  mode mixes with what is below and hides nothing.
- `visible`: the largest of `channels`. A layer that only gives its roughness to the result is visible.
- `covered_by`: when less than nine tenths show, the up to three layers that share most of its mask, measured on
  masks reduced to 512 texels.
- `hidden`, beside the list: the layers of which less than a tenth shows. An empty mask is one of them.

A layer whose picture is transparent in places hides less than its mask says; the review does not read pictures.
An instance is listed and not measured.

**The maps alone.** `layers=False` (`--layers off`, `"layers": false`) leaves the layers out: the report has no `layers`
and no `hidden`, the sheet has no picture of them, and the regions, the maps and `outside` are the same as with them. No
mask is read: the Glutton with five maps of 4096 takes 14 s instead of a minute and a half. Use it while the maps are being
tuned, and the whole review once at the end. It needs the exported maps or an ID map.

**What a mask costs.** In a production project a mask is evaluated only on the UV islands and where the masks of the
groups around it are above zero, and the sums read only the parts of the sheet it fills. The report is the same as when
each mask is evaluated whole. On 2026-12-24, 8 threads: the Glutton (307 layers at 4096) 355 s before and 80 s after, the
Colossus (134 layers at 4096) 133 s and 58 s.

## 6. The sheet

`paint-review.png` holds the ID map, the regions outside their accepted ranges, the maps and one picture per layer,
at most 256 texels on a side, eight in a row. In the picture of a layer, white is where it shows, red where a layer above hides it, black where it has no
mask. Under it is its name with `visible` in per cent.
