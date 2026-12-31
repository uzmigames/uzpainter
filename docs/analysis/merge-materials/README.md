# One material for a whole model

The owner asked on 2026-12-31 for a function that joins several materials, and their meshes, into one, so that a
model costs the game fewer draw calls. The reference was Magic Merge, an Unreal plugin on Fab. This page is the
contract between UzToolbox (the mesh), UzPainter (the maps) and UzEngine (which only calls the two). **State:
proposal. Assets3D and UzEngine agree with the split; no code is written.**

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

- **8192, near:** a quarter of the draw calls and no memory saved. The body, the saddle and the seat get sharper.
  The bridle gets coarser unless it is given more weight; today it has almost four times the texels of the body.
- **4096, far:** a quarter of the memory, and the body keeps about three quarters of its texels per cm. That fits
  the levels of detail seen from afar. With the shared fine grain of `../uz-material-format/` it may serve near too;
  its first experiment tells.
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
  "sheet": {"size": 8192, "gutter_texels": 16},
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

1. **Ranges** cover every triangle of the mesh once. `piece` and `region` keep their names, so dye areas and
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
8. **Variants** name only the maps that differ. The UV is the same for every skin.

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
