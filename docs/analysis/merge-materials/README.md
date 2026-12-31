# One material for a whole model

The owner asked on 2026-12-31 for a function that joins several materials, and their meshes, into one, so that a
model costs the game fewer draw calls. The reference was Magic Merge, an Unreal plugin on Fab. This page is the
contract between UzToolbox (the mesh), UzPainter (the maps) and UzEngine (which only calls the two). **State:
the owner said yes on 2026-12-31, Assets3D and UzEngine agree with the split. UzToolbox writes the mesh and the
plan with its operation `material.merge`, `UzPainter.exe merge` (`src/surface/SURFACE.md` §4) the maps. A variant
may carry `hues`, the numbers of the dyes of its pieces: UzPainter writes them into its colour ([tint.jpg](tint.jpg)).**

## What it gives, measured

First case: one outfit of the Destrier (`Assets3D/Creatures/Mounts/Destrier/Final`, read on 2026-12-31).

| Part | Surface | Texels per cm today, its own 4096 sheet |
|---|---|---|
| Body | 75,238 cm² | 12.4 |
| Saddle Moon | 44,674 cm² | 15.0 |
| Saddle Moon, seat | 13,285 cm² | 17.0 |
| Bridle Moon | 5,235 cm² | 45.6 |

The four parts become one. The table is computed from the surface and the UV use above, with 65 % to 75 % of the
new sheet filled; memory is three maps in BC7 with mips.

| Sheet | Materials | Memory | Texels per cm, the same for every part |
|---|---|---|---|
| Today, four of 4096 | 4 | 256 MB | 12.4 to 45.6 |
| One of 8192 | 1 | 256 MB | 17.8 to 19.1 |
| One of 4096 | 1 | 64 MB | 8.9 to 9.5 |

**Done with both programs on 2026-12-31**, a sheet of 4096 near and one of 2048 far, 2 threads:

| | Before | Near (levels 0 and 1) | Far (levels 2 and 3) |
|---|---|---|---|
| Materials | 4 | 1 | 1 |
| Memory | 256 MB | 64 MB | 16 MB |
| Texels per cm, body | 12.4 | 9.7 | 4.8 |
| Texels per cm, saddle | 15.1 | 9.7 | 4.8 |
| Texels per cm, seat | 17.0 | 9.7 | 4.7 |
| Texels per cm, bridle | 45.6 | 9.7 | 4.7 |

- 77.9 % of the sheet is covered. The mesh takes about 22 s, most of it in the packer and in reading the eight files back;
  the maps of one coat about 6 s.
- The levels, bones and weights read back are equal to the sources. The fringe has holes in its alpha, so it is left out by
  itself and stays in the delivered mesh as a second material.
- [Before, near and far with the same cameras](destrier-moon-packed.jpg), and [the four other coats](destrier-moon-coats.jpg).
  The dark triangle on the seat, far, is in the source too (`SKM_Destrier_SaddleMoon_LOD2.fbx`).

The size of the sheet is the owner's decision (2026-12-31):

| Sheet | For |
|---|---|
| 4096 | the near levels of detail; the most that a normal model gets |
| 2048 | the far levels |
| 8192 | only a display model when asked for, or a very large creature: a dragon, a boss |

- At 4096 this outfit takes a quarter of the memory and a quarter of the draw calls, the fringe apart. The body keeps 78 %
  of its texels per cm. The bridle loses most: it has almost four times the texels of the body today.
- The shared fine grain of `../uz-material-format/` is meant to give near detail back at this size; its first
  experiment tells whether it does.
- The merged model is a derived file per outfit. Saddles, bridles and coats stay as separate pieces, because the
  game and the catalogue change them.

## Who does what

| Step | Program |
|---|---|
| Read the meshes, choose the parts, join them on one skeleton | UzToolbox |
| Repack the UV islands into one sheet, for all levels of detail | UzToolbox |
| Write the merged mesh with the old UV beside the new, and the plan | UzToolbox |
| Read the plan and write one set of maps; again for each skin | UzPainter |
| Refuse or leave out a part, with the reason in the report | the one that finds it |
| Offer it in the editor | UzEngine, by calling the two |

UzPainter finds each texel through the old UV of the same triangle. It does not search the nearest surface, as
`transfer` does, so cloth never takes the paint of the skin under it.

## The plan, `uz/merge-plan/1`

UzToolbox writes it, UzPainter reads it. Paths are relative to the plan. Nothing in it needs the catalogue.

```json
{
  "schema": "uz/merge-plan/1",
  "name": "DestrierMoon",
  "sheet": {"size": 4096, "far_size": 2048, "far_from_level": 2, "gutter_texels": 16},
  "tangents": {"basis": "mikktspace", "normal_green_in": "up", "normal_green_out": "up"},
  "uv": {"new": "TEXCOORD_0", "old": "TEXCOORD_1"},
  "levels": [
    {"mesh": "DestrierMoon_LOD0.glb", "sha256": "...",
     "ranges": [
       {"first": 0, "count": 105060, "source": "body", "piece": "Body", "region": "Coat"},
       {"first": 105060, "count": 9754, "source": "saddle", "piece": "SaddleMoon", "region": "Leather"}]}],
  "sources": {
    "body": {
      "material": "Body", "size": [4096, 4096], "address": "clamp",
      "factors": {"base_color": [1, 1, 1], "roughness": 1, "metallic": 1},
      "orm": {"r": "occlusion", "g": "roughness", "b": "metallic", "a": null},
      "maps": {"BaseColor": {"file": "Body_BaseColor.png", "sha256": "..."},
               "Normal": {"file": "Body_Normal.png", "sha256": "..."},
               "ORM": {"file": "Body_ORM.png", "sha256": "..."}}}},
  "variants": [{"name": "Raven", "maps": {"body": {"BaseColor": {"file": "Raven/Body_BaseColor.png", "sha256": "..."}}}}],
  "left_out": [{"piece": "SaddleMoon", "material": "Fringe Moon", "reason": "alpha mask"}]
}
```

Rules:

1. **Ranges** cover every triangle of the mesh once. For a piece that comes from an engine kit, `piece` is the `id` of its
   `kit.json` (UzEngine, `docs/analysis/character-wardrobe/02-kit-json.md`). `piece` and `region` keep their names, so dye areas and
   hide/show are still found after the merge. All levels use the same sheet and the same `sources`.
2. **The old UV** lies in a layer with a name of its own. TEXCOORD_1 may already be in use by a model that did not
   come from us. The delivered mesh drops it.
3. **Repeating textures** (`address: repeat`, or UV outside 0 to 1) stay out, unless the caller asks to bake them
   out; the report then says how many texels per cm they lose.
4. **Factors** are multiplied into the maps. A map that a source lacks gets its neutral value: normal straight up,
   occlusion 1, emissive black, dye mask zero. A role that no source has is not written.
5. **Normals** are turned from the old tangents to the new ones.
6. **Always left out:** masked and translucent materials, hair, fringes and simulated cloth.
7. **A changed file** (another hash) is refused.
8. **Sheet sizes:** 4096 at most. 8192 needs `"allow_8192": "<reason>"` in `sheet`, and the report repeats the reason.
   The far set is the same layout, made smaller; the gutter must still hold there.
9. **Variants** name only the maps that differ. The UV is the same for every skin.
10. **Dye.** Two ways, chosen in the plan by `dye`:
    - `"applied"`, the default: each variant carries the hues of its pieces, and the colour is written into the one
      BaseColor. Any number of areas. This is for the fixed sets of a crowd.
    - `"mask"`: one RGBA dye mask on the new sheet, for a set that is dyed in the game. A mask has four channels, so the
      whole set has at most four areas; the plan names the channel of each area of each piece (`dye_areas`, as in the
      kit), and two pieces may share one. More than four is refused with the list of the areas.

    The player and the characters that mix and dye each piece are not merged at all (owner, 2026-12-31, in the window of
    UzEngine).

UzPainter reads it with `UzPainter.exe merge <plan.json> --out <dir> [--variant <name>]`. It writes the set, dilates
over the gutter, and prints a JSON report: texels per cm of each part before and after, the parts that lost detail,
the texels that no triangle covers, and memory before and after. An error is one JSON line with its reason.

### What the first version of the reader settled

Written on 2026-12-31 with the code. Each is a point the rules above left open; the reason comes with it.

| Point | How it is read | Why |
|---|---|---|
| `first`, `count` | triangles, in the order of the file; a mesh with faces of more corners is refused | how such a face is cut is not in the file, so the count would not be clear |
| `uv` in a GLB | `TEXCOORD_0`, `TEXCOORD_1`; an FBX gives the names of its layers | glTF has no names for UV layers |
| Repeats | a UV outside 0 to 1 is what repeats; `address: repeat` alone is accepted | `repeat` is the default of glTF, also for sheets that never do |
| `"bake_repeat": true` in a source | with `address: repeat`, writes the repeats out | rule 3 asks for the caller's word, and the plan had no place for it |
| `factors` | from 0 to 1; `base_color` and `emissive` (new, optional) multiply light, as in glTF; one that is left out is 1 | a map cannot hold more than 1; a source may glow without a map |
| Roles written | those with a map, or with a factor that changes something | a merged material has one factor, so the others must be in the map |
| No neutral value | without a BaseColor map `base_color` is needed, and without a channel for them `roughness` and `metallic`, when the role is written | rule 4 names none, and a guess would change the look in silence |
| `orm` | needed with an ORM map; the result is always r occlusion, g roughness, b metallic | the engine reads one order |
| `size` of a source | of its largest map; a map that is larger is refused | the texels per cm come from it |
| `far_size` | needs `far_from_level`, with a level from it on; each set is made from the levels that show it | a set that no level shows is a mistake in the plan |
| `gutter_texels` | at least 4 on both sheets | the side of a block of BC7: with less, one block holds two islands |
| Overlaps | two sources on one texel are refused; islands of one source with other paint are counted (`overlapping_texels`) | the first has no right answer; the second is often a hidden face |
| `dye_areas` | `[{piece, id, source, parts?, mask: {file, sha256}, channel, to?}]`; without `to`, the next free channel; there is no `DyeMask` in `maps` | the mask of a kit has its own channels, and two pieces may share one of the result |
| `applied` with `hues` | the formula of the catalogue, `Toolbox/catalog/src/hue.hlsli` of Assets3D (read 2026-12-31), on linear colour: `L` = brightness of the paint, place on the strip `saturate(0.5 + log2(L / middle) / 6) * 63`, between two steps in a straight line; the colour of the strip replaces the paint by the mask, the second row is added to roughness and metal, and what glows goes to the emissive | one look in the catalogue, in the game and in the merged set |
| `hue_strips` of the plan | `{file, sha256}` of `hues.png`, 64 x 2048, two rows a hue; needed when a variant has `hues` | the numbers mean nothing without their table |
| `hues` of a variant | `[{id, hues:[n,n,n,n]}]`, as the game saves an outfit: `id` is the `piece`, the place in the list is the channel r, g, b, a of its mask; 0 is as painted | no second form of the same thing |
| `middle` of a dye area | optional; the middle brightness of the paint under the mask, where the mesh lies on it, is measured without it | `dye.json` of a creature gives it, a kit does not |
| Names that are not here | refused | a typing error would change the result in silence |

Files: `<name>_<Role>.png`, `<name>_Far_<Role>.png` and `merge-report.json`, in `<dir>`. A variant goes to
`<dir>/<variant>/` with only the maps that differ; `same_as_base` in its report names the others. A map has 16 bits when
one of its sources has.

## The hues, tried on a real piece

The Moon saddle of the Destrier with its seat, two materials made one (2026-12-31, [tint.jpg](tint.jpg)): eight dye areas and two sets of four
hues. The middle of each area, measured here on the merged sheet, and what `dye.json` of the creature says: cloth 0.01084 and 0.01075,
leather 0.01655 and 0.01633, metal 0.19719 and 0.18886; on the seat 0.25211 and 0.25123 for the metal. A set of 4096 took 9 s.

## What UzToolbox does not do yet

- Morph targets (blend shapes) are not carried over: a mesh that has them is refused with that reason.

## When it is done

- The merged Destrier outfit beside the separate one, same cameras and light, near and far, with the numbers above
  measured again and the four skins.
- The levels of detail, bones and weights compared with the source: equal.
- A model that did not come from the catalogue goes through by command line alone.
