# `detail`: the shared fine detail of a set

`UzPainter.exe detail --plan <plan.json> --out <folder>` lays the small tiles of `assets/detail` on a finished set of maps: it writes where each
tile goes, how it is turned, and the material that joins them in UzEngine. The format is decided in
`docs/analysis/uz-material-format/07-format.md`. It runs on the processor; the bytes do not depend on the number of threads.

## Files it writes

| File | Holds |
|---|---|
| `<name>_Detail.png` | the weight of tile 1 to 4 in red, green, blue and alpha; a quarter of the side of the base; together at most 255 |
| `<name>_DetailTurn.png` | only with a tile that has a direction: cosine and sine of one angle per UV island, `v * 2 - 1`, a quarter of the side |
| `<name>_ORM.png` | only with `thickness`: the ORM given, with the light that goes through in its alpha (0 solid, 1 thin flesh) |
| `<name>.uzmat` | the material graph, of nodes the engine has |
| `<name>_surface.json` | `uz/surface/1`: the maps with colour space, side and SHA-256, the tiles, and what the set has |
| `<name>_detail-report.json` | `uz/detail-report/1`: square centimetres per region and tile, the tiles left out, the angles |

Files with these names are written over, never those of the plan. A `<name>_DetailTurn.png` of an earlier run is **removed** when no tile has a
direction. Albedo, Normal, Emissive and Height are not copied: import each file under the name `texture` that `<name>_surface.json` gives it.

**Cooked for UzEngine:** `UzPainter.exe cook-uzengine --set <name> --out <other folder> ...` cooks the four maps, with `<name>_ORM.png` of this command
as `--orm` when there is a `thickness`: its alpha is kept. `UzPainter.exe cook-uzengine --out <dir> --linear <png> ...` cooks `<name>_Detail.png`,
`<name>_DetailTurn.png` and the tiles of the library. Lay the textures in the folders of `engine` with the `.uzmat` of this command; the `.uzmat` of
`cook-uzengine`, which has the same name, is not used.

## The plan (`"schema": "uz/detail-plan/1"`)

Paths are relative to the plan. A file is `{"file": ..., "sha256": ...}`, and one that has changed is refused.

| Name | What it is |
|---|---|
| `name` | begins the names of the files |
| `mesh` | a file, and if needed `material` (the set, when the mesh has several) and `unit_cm` |
| `maps` | `Albedo`, `Normal`, `ORM`, of one size, and `Emissive` and `Height` if there are any. An Albedo with holes in its alpha makes the material masked |
| `height_cm` | needed with a `Height`: the centimetres from its white down to its black. It becomes the `relief` of the material |
| `normal_green` | `up` or `down`: the green of the Normal **as the engine holds it** |
| `id_map` | the ID map, at least a quarter of the side of the base |
| `library` | the `library.json` of the tiles |
| `regions` | by name: `colour` `[red, green, blue]` on the ID map, and optionally `tile`, `amount` (0 to 1, default 1), `flesh` (default false) |
| `strength` | optional, by tile: `tone`, `relief`, `roughness`, in place of those of the library |
| `thickness` | optional: a file and `thin`, `black` or `white`: which of them is thin in the map. Needs a region that is `flesh` |
| `engine` | `textures` and `tiles`: the folders of the engine's content that hold the maps and the tiles |

Every colour that the ID map shows on more than 1 % of the surface needs a region, without `tile` if it takes none.

```json
{
  "schema": "uz/detail-plan/1", "name": "T_Beast_Body",
  "mesh": {"file": "SKM_Beast.glb", "sha256": "..."},
  "maps": {"Albedo": {"file": "T_Beast_Body_BaseColor.png", "sha256": "..."}, "Normal": {"file": "...", "sha256": "..."}, "ORM": {"file": "...", "sha256": "..."}},
  "normal_green": "up",
  "id_map": {"file": "Beast_ID.png", "sha256": "..."},
  "library": {"file": "../assets/detail/library.json", "sha256": "..."},
  "regions": {
    "Skin": {"colour": [255, 0, 0], "tile": "skin", "flesh": true},
    "Horn": {"colour": [0, 255, 0], "tile": "horn", "amount": 0.8},
    "Eye": {"colour": [0, 0, 255]}
  },
  "thickness": {"file": "Beast_Thickness.png", "sha256": "...", "thin": "black"},
  "engine": {"textures": "Characters/Beast/Textures", "tiles": "Shared/Detail"}
}
```

## What it decides

- **More than four tiles:** the four that cover the most of the surface stay, the widest in red. `left_out` of the report names the others and their
  regions, which show the base alone.
- **Repeats** of a tile: the side of the sheet in millimetres, from the areas of mesh and UV, over the size of the tile.
- **The angle** is 0 where the long way of the part points down on the sheet and grows as it turns to the right, up to half a turn. A part is what
  hangs together in space within one region. Of an island with several, the one that covers the most of it with a turned tile counts.

## The library (`"schema": "uz/detail-library/1"`)

`tiles`, by name: a file, `size_mm` of the whole tile, `directional` (its fibres run down the picture), the usual `strength`, and `shows`. A tile is
512 x 512, wraps, and has the mean 0.5 in each channel: red light and dark, green normal Y (up), blue roughness, alpha normal X. A name keeps its
picture: a new picture takes a new name.
