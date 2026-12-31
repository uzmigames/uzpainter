# One material for a whole model

The owner asked on 2026-12-31 for a function that joins several materials, and their meshes, into one, so that a
model costs the game fewer draw calls. The reference was Magic Merge, an Unreal plugin on Fab. This page is the
contract between UzToolbox (the mesh), UzPainter (the maps) and UzEngine (which only calls the two). **State:
the owner said yes on 2026-12-31, Assets3D and UzEngine agree with the split; no code is written yet.**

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

The size of the sheet is the owner's decision (2026-12-31):

| Sheet | For |
|---|---|
| 4096 | the near levels of detail; the most that a normal model gets |
| 2048 | the far levels |
| 8192 | only a display model when asked for, or a very large creature: a dragon, a boss |

- At 4096 this outfit takes a quarter of the memory and a quarter of the draw calls. The body keeps about three
  quarters of its texels per cm. The bridle loses most: it has almost four times the texels of the body today.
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
  "uv": {"new": "UVMap", "old": "UVSource"},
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

## What UzToolbox needs first

- Repacking of single UV islands. Today `atlas_sections` lays whole textures side by side, all of one size.
- A weight per part for its share of the sheet: by surface, with a factor the caller may set.
- Weights, joints, part names and levels carried over unchanged.
- Morph targets are not read today (`docs/export-and-delivery.md` of the toolbox, `not_read`). Until they are, a
  mesh that has them is refused with that reason.

Assets3D says when the toolbox is free to be changed.

## When it is done

- The merged Destrier outfit beside the separate one, same cameras and light, near and far, with the numbers above
  measured again and the four skins.
- The levels of detail, bones and weights compared with the source: equal.
- A model that did not come from the catalogue goes through by command line alone.
