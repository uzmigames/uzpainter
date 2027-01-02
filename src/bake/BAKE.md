# The mesh maps from a plan (`UzPainter.exe bake`)

Decision 440. One JSON file names the two meshes and the ray distances; one command makes the maps of the
texture set, without a project, a window or the reference program. Rays run on the graphics card
when there is one (`gpu_rays.h`), else, or with `--gpu-backend vulkan`, on the processor. The two
agree to the noise of single precision, not to the byte.

```
UzPainter.exe bake plan.json --out folder [--size 1024] [--gpu-backend dx12|vulkan]
```

It writes `<name>_<map>.png` for each map, 16 bits a channel (ID 8), and `<name>_bake.json`. The same report goes to
stdout. Nothing is written unless every map was made. `--threads` and `--memory-gb` hold as for every
command. Exit status: 0 done, 1 the plan, a file or the bake failed, 2 usage error.

## 1. The plan, `uzpainter/bake/1`

Paths are relative to the plan. An unknown key is an error, and all errors of a plan are told at once.

| Key | What it says | Default |
|---|---|---|
| `schema`, `name` | `"uzpainter/bake/1"`; how the files begin | needed |
| `mesh` | The low, with its UV: FBX or glTF | needed |
| `texture_set` | The material of the low to bake | its only one |
| `high` | The high mesh, or a list of them. A file in another unit is brought to the low's | needed |
| `rays_cm` | How far the rays search, the shortest first: a distance for both sides of the low, or `[in front, behind]` | needed |
| `legend` | The regions and their colours (`id-legend-v1`) | the materials of the high and their colours |
| `labels` | A `.npy` with one whole number per triangle of the high: its place in the legend | the colour of its material |
| `parts` | The parts of the low (`uzpainter/uv-parts/1`, `src/uv/UV.md`), each with its `material` | no parts |
| `kin`, `loose`, `own_first` | §2; they need `parts` | none |
| `size` | 128 to 4096, a power of two | 4096 |
| `average_normals` | Rays leave along the mean of the normals of a corner, so a hard edge opens no gap | true |
| `ao` | `{distance_cm, rays}` | 50, 64 |
| `curvature` | `{radius_cm, rays}` | 1, 16 |
| `thickness` | `{distance_cm, rays, spread}`, the spread in degrees | 10, 16, 30 |
| `normal_format` | `opengl` or `directx` | `opengl` |
| `maps` | Some of Normal, AO, WorldSpaceNormal, Position, Curvature, Thickness, ID, Height | all but Height |
| `height` | How far Height goes, §4: `{limit_cm, regions}` | as far as the hits |
| `padding` | §3, in texels | 24 |

The region of a triangle comes from `labels` or from the colour of its material: the diffuse colour of an FBX, the
base colour factor of a glTF or GLB. A material without one is white.

## 2. Rays of several lengths

A short ray keeps to its own piece and misses where the low lies far from the high; a long one reaches the piece next
door. So every texel is cast with the first distance, those without a hit with the next, and so on. With `parts` that
name their materials, a hit of a longer ray counts only on

- the material of the part the texel lies on, or
- one that `kin` allows it: `"kin": {"Skin": ["Wound", "Nail"]}` lets skin show wounds and nails.

The hits of the first distance are kept whatever they show; the report says how many are of another region.

`"own_first": true` lets the longer rays correct the first one: where it shows a region the part may not, as a ray does that
starts under a bent plate and meets the core beneath, the texel takes the first longer ray that shows one it may, and keeps
the first hit where none does.

`loose` names the material of sheets that hang free over other pieces, such as an apron over the legs. Where the first ray of a
texel of another part meets one, it met what hangs in front and not its own piece: the texel counts as a miss and
goes to the longer rays. A patch thinner than 5 texels stays, since that is how far a border slips.

## 3. Texels without a hit

A texel no ray gave a hit takes the values of the nearest one that has it, up to `padding` texels away, and so does the
space between the islands. Beyond that AO and ID are 0, the Normal map is flat and the others hold the bake's neutral value.

## 4. Height

`<name>_Height.png` is the way from the low to the high along the ray that made the Normal map, in one channel of 16 bits, linear. 1 is
the outermost point and 0 the deepest, as the surface relief of UzEngine takes it, which only sinks. It is measured from the ray itself
and not from the Position map, whose 16 bits make steps on a long body.

```json
"maps": ["Normal", "AO", "ID", "Height"],
"height": {"limit_cm": [0.6, 1.4], "regions": {"FinBone": 0, "Mouth": [0, 0.5]}}
```

- A limit is one distance for both sides of the low or `[outward, inward]`; `regions` gives the parts of one material (`parts`) their own.
- **The range is the widest of the limits**, whatever the mesh holds, so the texture sets of one model that have the same limits agree where
  they meet. Without `height` the range is what the rays found, less 0.05 % of the texels at each end, and differs from set to set.
- **A hit beyond the limit of its region** met something else, such as the root of a fin or the bottom of a fold. It takes the height next
  to it, up to `padding` texels away as in §3, and further away its limit.

In the report `maps.Height` has `depth_cm`, from 1 down to 0; `white_cm`, how far the white lies out of the low; `found_cm`, the deepest and
the outermost the rays found, to choose the limits by; and `beyond_the_limits`, the share of the hits.

What is painted on top is added by the paint plan (`src/python/PAINT.md` §4), and `cook-uzengine --height <png> --height-cm <depth_cm>`
writes the depth into the material.

## 5. The report

`hit_fraction` and `hit_fraction_first_ray` are over the texels the UV covers; `rays` counts the texels of each distance;
`without_hit_filled` those that took their neighbour's value; `triangles_without_uv_area` the triangles of the low that
cover no texel (a low where none covers any is refused). With regions: `regions_missing` (in the legend and not in the
map), `of_its_own_region`, and per part `hit`, `by_a_longer_ray`, `of_another_region`. `cast_by` names the card, or
`processor`. `seconds` splits the time.

## 6. Measured (2026-12-24)

The Abyssal Glutton of Assets3D: 2.9 million triangles high, 99 thousand low, 67 parts, 18 regions, rays of 0.8 and 3 cm, seven
maps at 4096, on an RTX 4090.

| | Seconds | Peak memory |
|---|---|---|
| This command | 12 | 2.8 GB |
| Two at once, `--threads 8 --memory-gb 8` each | 16 each | 2.8 GB each |
| One pass of the former script, seven jobs in a project | 51 | 2.7 GB |

The files of the pair are byte-identical to the one alone. Against the registered bake of the creature, two passes joined by a
script: the share of texels with a hit is 0.9738 in both, and the world normals and positions are the same. Apart by more than one
8-bit step are 0.9 % of the Normal map (three quarters of it where the first ray met nothing), 1.1 % of the ID (97 % there) and
0.5 % of the AO.
