# The UV of a low (`UzPainter.exe uv`)

Decision 436. `uv unwrap` cuts, flattens and packs a triangle mesh and gives the same mesh back with
the UV. `uv check` measures the UV of any mesh and writes nothing. Neither needs a GPU, a window, a
project or the reference program. This is UzPainter's own unwrap: it does not reproduce the
reference program's Auto-Unwrap, which stays refused at project creation
(`docs/architecture/12-mesh-import.md` §8).

```
UzPainter.exe uv unwrap low.fbx --parts parts.json --out folder
UzPainter.exe uv check  low.fbx [--parts parts.json]
```

The report goes to stdout as JSON, progress and failures to stderr. Exit status: 0 every check
passed, 1 a check or the command failed, 2 usage error.

## 1. In

**The mesh.** FBX (binary, 7.0 or newer) or glTF/GLB, triangles only, at most 1,000,000 of them. Its unit is
the file's; every measure is taken in metres, after the transform of each object. An object that is
mirrored or flat is refused. Two objects may not share one geometry in an FBX.

**The parts file**, `uzpainter/uv-parts/1`. An unknown key is an error.

| Key | What it says | Default |
|---|---|---|
| `schema` | `"uzpainter/uv-parts/1"` | needed |
| `parts` | A name each, or `{name, material, density, cuts, up, seen_from, open_borders}` | needed |
| `face_part` | Per face of the file, in its order, the index of its part in `parts` | needed |
| `up`, `seen_from` | The two directions, for the parts that give none | the up axis of the file's scene |
| `seams`, `not_seams` | Pairs of vertex numbers: edges that must be, or must not be, cut | none |
| `sheet`, `gap_px`, `border_px` | Side of the sheet, least gap between islands, least distance to the edge, in texels | 4096, 40, 20 |
| `stretch` | A part whose stretch (p90) is above this gets more cuts | 1.4 |
| `limits` | `{stretch_p90, over_2, used}`: what the result has to reach to be saved | 1.45, 0.03, 0.5 |

| Key of a part | What it says | Default |
|---|---|---|
| `material` | The region of the high it shows. The unwrap does not read it; a bake does (`src/bake/BAKE.md`) | none |
| `density` | Texels per centimetre against a part of density 1 | 1 |
| `cuts` | How many cuts more than the needed ones it may get | 6 |
| `up` | The direction that points up in the sheet | `up` of the file |
| `seen_from` | Where the player sees the part from: seams go to the other side | `seen_from` of the file |
| `open_borders` | How many of its borders are real openings, the longest first. The others are holes a seam need not reach | measured, §2 |

Directions are in the space of the vertex positions as the file stores them (z up in an FBX that
Blender wrote, y up in a glTF). In a glTF, vertices of an object at the same position count as one:
the format splits a vertex at every hard edge.

## 2. Seams

A border between two parts is always a seam, and each connected piece of a part is one island. A
piece is opened to a disk by the cheapest cut: a tree of cheapest paths to its border, and the dual
tree of the longest loops, leave the few edges that have to go (Erickson and Har-Peled 2004; Erickson
and Whittlesey 2005). An edge is cheap in a groove and on the side nobody sees. What shows is the
share of the sky a face sees past the whole mesh (96 Embree rays) times how far it faces `seen_from`.
A closed piece is opened from its most hidden point. A deep cone gets one cut from the tip.

A hole narrower than 0.22 of the piece (its length over 2π, against the radius of a disk of the same
area) is closed for the cut and the start, and is a hole again in the result. A cut that meets it goes on along
its rim, which costs nothing.

While the p90 of the stretch is above `stretch`, more cuts are tried from the places that stretch
most, each the cheapest path to a border. A cut stays when it lowers the p90 by 4 %, or the mean by
5 % without raising the p90 by more than 2 %. Up to four ways to cut go on side by side, and the best
one wins. If that is not enough and the piece has holes from 0.08 to 0.22 wide, such as the sockets of
the claws in a foot, the search is made again with these open.

## 3. The flat shape

The start maps the border to a circle (Tutte 1963). Newton steps then lower the symmetric Dirichlet
energy, whose Hessian is made positive definite mode by mode (Smith, De Goes and Kim 2019). A step
stops before any triangle turns over. If the border of the result crosses itself, the piece is
flattened again from the start with a barrier on the border (after Smith and Schaefer 2015), and a
step also stops before a border point meets a border edge. The reach of the barrier shrinks in four
stages, so that a near contact does not hold the rest back.

## 4. Up

An island is turned so that `up` points up: along the mean slope of the height, or along its long
axis when it is slender and that lies near.

## 5. The sheet

All islands get one scale, times the density of their part, and none is turned. Each is a mask on a
grid of 1024 cells a side, and goes to the first free place. The largest scale over 32 orders wins. The gap
and the border are kept by the distance between cells, so they hold at any angle.

## 6. The check

What counts is what the file holds: the FBX and the GLB are read back, compared with the input corner
by corner (positions, normals, materials, names, face order) and measured. A result that misses
one check is not saved: the report still goes to stdout, with `"saved": false`.

| Check | How it is measured |
|---|---|
| `islands` | As many as connected parts. Two triangles are of one island when they share an edge with the same UVs |
| `overlapping_pairs` | Pairs of triangles, neighbours included, with a common area over 1e-12 of the sheet, by exact clipping |
| `flipped`, `zero_area`, `outside` | Triangles turned over, below 1e-12 of the sheet, beyond 0–1 |
| `gap_px`, `border_px` | The shortest distance between borders of two islands, and to the edge of the sheet |
| `stretch_p90`, `stretch_over_2` | The larger over the smaller singular value of the surface-to-UV map, weighted by area; the share of surface over 2 |
| `used` | The share of the sheet that islands cover |

These are the definitions of the Assets3D validator, `Pipeline/uv/validate_uv_mesh.py`.

## 7. Out

In `--out`, which may not be the folder of the input:

| File | What it is |
|---|---|
| `<name>.fbx` | From an FBX: the same file with its first UV set replaced. Every other byte of every node stays, except the stored tangents and binormals: they belong to the old UV and are left out. From a glTF: a new FBX 7.4 with the same objects, transforms, positions, normals and materials |
| `<name>.glb` | The mesh in metres, y up (by the node's matrix). One primitive per material, its faces in file order |
| `uv-report.json` | The report: the sheet, the checks and, per island, stretch, density, cuts, seam length, box and colour |
| `uv-layout.png` | The layout, a colour per part |

A GLB holds meshes, materials (name and base colour) and one UV set: no skeleton, animation or image. The same input
gives the same bytes.

## 8. Measured

Texels at 4096, defaults everywhere but the density of each part, as delivered, and the directions of the
Gnawer's parts. The Gnawer was also measured in Blender with the Assets3D validator, on both files, with the
same numbers. It took 27 s on a desktop with 32 threads, 18 s of them for the sheet.

| Low | Triangles, islands | p50 / p90 / p95 | Over 2 | Gap, border | Used | The UV it was delivered with (p90, over 2, used) |
|---|---|---|---|---|---|---|
| Abyssal Gnawer | 57,680, 133 | 1.13 / 1.39 / 1.55 | 1.5 % | 40.3, 20.0 | 53.8 % | 1.41, 1.7 %, 53.2 % |
| Abyssal Broodling | 27,104, 78 | 1.06 / 1.26 / 1.44 | 1.5 % | 40.2, 20.0 | 60.5 % | 1.28, 1.5 %, 61.3 % |
| Abyssal Cinder Tick | 56,592, 49 | 1.04 / 1.25 / 1.37 | 0.6 % | 40.3, 20.0 | 49.2 % | 1.26, 0.6 %, 48.7 % |

The Tick needs `limits.used` below 0.5: its large plates leave more of the sheet empty.

Name the parts, also where the mesh is welded from one to the next: a border between two parts is a seam.
The same Gnawer given as one part is one closed surface with a mouth and limbs. The search for its cuts took
seven minutes, and the result, p90 2.27, was not saved.
