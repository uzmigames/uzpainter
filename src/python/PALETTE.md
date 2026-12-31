# Palettes: the colour variant of a finished paint

A palette is one JSON file that says which colours of a painted project change, by the names of its groups and
layers. Masks, relief, roughness and everything it does not name stay as they are. Applying it makes a variant of a
finished creature without its paint script.

```
UzPainter.exe recolor Tick.uzp --palette abyss.json --out "Tick - Abyss.uzp"
UzPainter.exe export "Tick - Abyss.uzp" --config export.json --app-version 1 --build 1
```

`recolor` only reads the project it is given and refuses an `--out` that exists. On an open project,
`uzpainter_native.layerstack.apply_palette(palette)` takes the file or a dictionary, and MCP has `apply_palette {palette}`.
Both are one transaction.

## 1. The file

```json
{
  "schema": "uzpainter/palette/1",
  "name": "Abyss",
  "shift": {"hue": 120},
  "groups": {
    "Skin": {
      "shift": {"hue": 118, "chroma": 0.8, "lightness": 0.95},
      "layers": {
        "Dark fantasy tone": {"color": [56, 70, 60]},
        "Veins": {"color": "#106832", "emissive": "#0A8030", "opacity": 0.9}
      }
    },
    "Carapace": {
      "layers": {
        "Crust base": {"emissive": {"by": "chroma", "ramp": [[0.03, "#000000"], [0.12, "#38F06E"]]}}
      }
    }
  },
  "layers": {"Furnace through the skin": {"emissive": [22, 206, 74], "opacity": 0.5}}
}
```

- `name` ends the names of the images the palette makes.
- `shift`, `groups` and `layers` describe a list of layers: at the top the root layers, in a group its own. A group
  takes the same three, so groups go as deep as the project's.
- `shift` holds for every colour of the list and of the groups in it that no layer entry changes. A group's own
  `shift` replaces the one above; `{}` stops it.
- A project with several texture sets names them: `"texture_sets": {"Body": {"shift": ...}, "Eyes": {...}}`.

A layer takes:

| Key | What it does |
|---|---|
| `color` | changes its BaseColor; the layer must write that channel |
| `emissive` | changes its emissive colour; a layer that has none starts to emit |
| `opacity` | its opacity in every channel it writes, or `{"BaseColor": 0.5, "Emissive": 1}` |
| `visible` | shows or hides it |

`color` and `emissive` are one of:

| Value | Result |
|---|---|
| `"#38463C"` or `[56, 70, 60]` | that sRGB colour, instead of the colour or image it had |
| `{"shift": {"hue": 120, "chroma": 0.8, "lightness": 0.95}}` | its own colours turned |
| `{"ramp": [[0, "#010604"], [1, "#E2FFC4"]], "by": "lightness"}` | its own colours looked up in the ramp |
| `{"image": "crust_tile.png"}` | another image, relative to the palette, in the projection the layer has |

An `emissive` with a shift or a ramp on a layer that has no light reads the layer's own BaseColor, so the hairlines of
a crust can glow without a second image.

## 2. The colours

Shifts and ramps work in OKLab, where equal steps look equal. `hue` is added in degrees (red is near 29, green near
142, blue near 264), `chroma` and `lightness` multiply. A ramp reads the lightness of a colour, 0 to 1, or with
`"by": "chroma"` how far it is from grey, where 1 is a chroma of 0.32. Between two stops the stored sRGB values are
interpolated. What leaves sRGB is clamped.

Rock and crust are close to grey: in the basalt swatch of the Abyssal Cinder Tick 97 % of the texels are under 0.03
of that scale and its orange hairlines are from 0.03 to 0.18, so the ramp that lights them starts there.

An image is changed texel by texel and becomes a new image of the project, at its own depth, with its opacity. The
old one stays in the file: the project's history uses it.

## 3. What is checked

The whole palette is read and matched before anything changes. Every problem comes in one message: an unknown key, a
group or a layer that is not there, two layers of one name, a colour that is not one, a file that cannot be read, a
channel the stack does not have. A project under OCIO is refused.

`returned["palette"]`, and the output of the command, is
`{schema, name, changed: [{layer, channels}], kept: [layer], images: [name]}`. `kept` lists the layers under a
`shift` whose colour comes from something it cannot turn: painted strokes, a procedural or a material.

## 4. Measured

The green Tick, 2026-12-23: the project of the Abyssal Cinder Tick (62 layers, 4096) and a palette of 3 KB give the
variant that took a second paint script and nine new swatches. The command takes 3 s. The mean difference to the
maps of the hand-made variant is 0.7 codes of 255 in the base colour and 0.5 in the emissive; the original differs
from it by 15.6 and 8.7.
