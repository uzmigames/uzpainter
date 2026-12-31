# 07. The format `uz/surface/1`

Decided on 2026-12-31 from the owner's choices in [05](05-experiment-result.md) and [06](06-second-round.md), and from the code of
UzEngine as it stands (commit a0705c4d8, read only). It replaces the shader sketch in [03](03-proposal.md): **the detail runs as a material
graph (`.uzmat`), with nodes that the engine has**, so no line of the engine changes for it.

## Files of a set

| File | R | G | B | A | Colour space | Side |
|---|---|---|---|---|---|---|
| `_Albedo` | colour | | | opacity, if any | sRGB | base: 2 mm a texel |
| `_Normal` | X | Y | Z | | linear | base |
| `_ORM` | occlusion | roughness | metal | **light through: 0 solid, 1 thin flesh** | linear | base |
| `_Detail` | weight of tile 1 | 2 | 3 | 4 | linear | a quarter of the base |
| `_DetailTurn` | cosine | sine | | | linear, `v * 2 - 1` | a quarter; only when a tile with a direction is used |
| `_Emissive` | colour | | | | sRGB | half; only when something glows |
| `<set>.uzmat` | the graph that joins them | | | | | |
| `<set>_surface.json` | what was written, see below | | | | | |

- **Weights** add up to at most 1. The rest is the base alone.
- **Turn** is one angle for each UV island, along the long axis of the part, from 0 to half a turn. It is spread past the edge of the island, so
  no filter mixes two islands.
- **Light through** is free to use: every reader of the ORM in the engine takes red, green and blue only, and the import keeps the alpha. The
  engine does not read it yet; `<set>_surface.json` says `"light_through": true` when it holds something, because the alpha of older files is 1.

## A tile of the library

512 x 512, wraps, holds only what is finer than the base, and has the mean 0.5 in each channel, so far mips become "no change" by themselves.

| R | G | B | A |
|---|---|---|---|
| light and dark | normal Y | roughness | normal X |

`assets/detail/library.json` (`uz/detail-library/1`) gives each tile a name, a file with its sha256, the size of the whole tile in millimetres,
whether it has a direction, and its usual strengths (tone, relief, roughness). A name keeps its picture: a new picture takes a new name.

## What the graph computes

For each tile k that the set uses, with `turn = (c, s)`:

1. `uv_k = rotate(uv, turn) * repeats_k`; `repeats_k` = side of the sheet in millimetres / size of the tile. The side comes from the areas of mesh and UV.
2. `slope += rotate_back(xy(tile_k)) * weight_k * relief_k`, with `slope` begun from the normal map.
3. `colour *= 1 + (r_k * 2 - 1) * weight_k * tone_k`, `roughness += (b_k * 2 - 1) * weight_k * rough_k`.

A graph has room for 16 textures: this takes at most 9. There is no branch on the distance in a graph, so near levels of detail take this material and
the far ones (2 and 3) take the plain one, with the same files and without the tiles.

## What UzPainter does

`UzPainter.exe detail --plan <file> --out <folder>` reads a plan `uz/detail-plan/1`: the mesh and its set, the finished maps, the ID map with a
tile for each region, and optionally the thickness map with the regions that are flesh. It writes the files above and the report. When the regions name
more than four tiles, the four that cover most of the surface stay, and the report names the others.

## Left for the engine, when its owner wants it

| What | Why it is not in the graph |
|---|---|
| Reading "light through" from the alpha of the ORM | The subsurface model takes its thickness from a texture of its own |
| A branch that skips the tiles by distance inside one level | A graph has no branch |
