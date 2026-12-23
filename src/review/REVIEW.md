# The review of a paint

`review_paint` reads the open project and, when asked, a folder of exported maps, and writes two files:
`paint-review.json` and `paint-review.png`. It answers three questions that a render does not: what each material
came out as in numbers, which layers the ones above them hide, and what every mask looks like. It changes nothing
in the project.

## 1. In

```python
import uzpainter
report = uzpainter.diagnostics.review_paint(
    "review", maps="maps", names={"Plate": "#A02830", "Skin": "#38B048"}, id_map="Body_ID.png", stack=None)
```

MCP: `paint_review {path, maps?, names?, id_map?, texture_set?, stack?}`. Without Python or a server, on a saved project:

```
UzPainter.exe review Creature.uzp --out review --maps maps --names names.json [--id-map Body_ID.png] [--texture-set Body]
```

- `maps`: the folder of the exported PNG files. The last word of a name says what the file holds: `BaseColor`,
  `ORM` (or `OcclusionRoughnessMetallic`), `Roughness`, `Metallic`, `Emissive`, `Opacity`. Any other file is on
  the sheet and is not measured.
- `id_map`: the ID map as a PNG. Without it, the ID mesh map of the texture set.
- `names`: the regions by colour (`--names` is a JSON file of them). Without them, each colour of the ID map that has at least one texel in 5,000 is
  a region, except black.

## 2. Regions

A colour within 30 codes of a region's, summed over the three channels, belongs to it. A map of another size than
the ID map reads the texel of the ID map under each of its own. Per region, in codes from 0 to 1:

| Field | What it is |
|---|---|
| `texels`, `share` | its size in the ID map, and as a part of the whole sheet |
| `colour` | the median of each channel of the base colour, `#RRGGBB` |
| `value` | the largest channel of the base colour as stored: the 5th, 50th and 95th percentile |
| `saturation` | (largest - smallest) / largest: the 50th and 90th |
| `roughness` | the 10th, 50th and 90th |
| `metallic` | the 50th and 99th |
| `glow` | the share of texels whose emissive is over 8 codes of 255, and the 99th percentile of the emissive |
| `cut_out` | the share of texels whose opacity is at most a half |

## 3. Layers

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

## 4. The sheet

`paint-review.png` holds the ID map, the maps and one picture per layer, at most 256 texels on a side, eight in a
row. In the picture of a layer, white is where it shows, red where a layer above hides it, black where it has no
mask. Under it is its name with `visible` in per cent.
