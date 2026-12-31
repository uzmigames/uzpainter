# 06 — Baking

Implements D5 (`05-resolution.md`) and owner answer Q9 (decision 022: CPU baking needs no GPU; the GPU path runs on DX12 and Vulkan). Requirements: BAK-01…08, INT-13, PRJ-04 (`docs/prd.md`). Reference facts: the public `baking` API documentation and the vendor's public mesh-map settings pages (`docs/analysis/reference-parity/03-baking.md` is quarantined, historical context only); pipeline practice: `docs/analysis/assets3d-pipeline/03-bake-settings.md`.

## 1. Backends

```cpp
struct IBaker { virtual Capabilities caps() = 0;              // which usages, max resolution, determinism class
                virtual JobHandle bake(const BakeRequest&) = 0; };   // one texture set, enabled usages, settings, input revision
```

- **`EmbreeBaker` (v1 reference).** Embree 4.x from upstream (Apache-2.0), pinned version and build configuration (ISA set, internal tasking or TBB, no fast-math), vendored with its notices. Needs no GPU: CPU baking runs on the Windows/CPU/ISA configurations qualified for the pinned Embree build; unsupported configurations receive an explicit capability error; cross-machine repeatability is measured separately (below). No vendor binary is used or consulted.
- **The card's rays (production bakes, §3.4).** `src/bake/ray_caster.h` lets the Embree baker hand its rays to another caster, and `src/bake/gpu_rays.*` is the one there is: DX12 inline ray queries. Only a production bake asks for it; an exact bake casts on the processor.
- **`GpuBaker` (later, optional; DAG node P4-DXR).** Same `BakeRequest`, same sample sequences, two backends on the vendored render core (`13-engine-integration.md` §2): **DX12** with DXR Tier 1.1 and SM6.5 `RayQuery` kernels (the vendored capability check tests only Tier 1.0 — `docs/analysis/uzengine-renderer/10-review-response.md` F04 — and is extended in UzPainter's copy, `13-…` §3.4) and **Vulkan** with `VK_KHR_ray_query` and `VK_KHR_acceleration_structure` (added by UzPainter; the vendored code has no Vulkan ray tracing). UzPainter builds the acceleration structures from the high-poly streams with explicit vertex strides (`12-mesh-import.md` §2). Each backend is qualified separately against the Embree outputs and the reference goldens; the GPU path is never a requirement for importing maps or stack operations.

Determinism: fixed per-texel sample addressing (Hammersley by texel index and sample id), fixed reduction order, tile-based work partitioning independent of thread count → repeatable on one build and configuration. Cross-machine bit identity is measured on the qualified CPU/ISA matrix, not promised.

## 2. Bakers and parameters

Ten `MeshMapUsage` bakers: `Normal`, `WorldSpaceNormal`, `ID`, `AO`, `Curvature`, `Position`, `Thickness`, `Height`, `BentNormals`, `Opacity`. Parameters mirror the reference program's dynamic `Property` model: `BakingParameters.common()` (common + detail), `baker(usage)`, `set({Property: value})`, `Property.{value,name,short_name,label,widget_type,enum_values,enum_value,properties}`.

| Group | Keys (reference short names) |
|---|---|
| Common | `OutputSize` (log2 pair), `DilationWidth`, `ApplyDiffusion` |
| Detail (high-poly) | `HipolyMesh` (pipe-joined `file:///` URLs), `LowAsHigh`, `CageMode` (Distance-based / Automatic / Custom file), `CageMesh`, `MaxHeight`, `MaxDepth`, `RelativeScale`, `SmoothNormals`, `IgnoreBackface`, `FilterMethod` (Always / By mesh name), `LowpolySuffix` `_low`, `HipolySuffix` `_high`, `BackfaceCullingSuffix` `_ignorebf`, `SubSampling` (None / 2×2 / 4×4 / 8×8), `SkewFaceBehavior`, `OffsetMap` |
| AO / BentNormals | `NbSecondary`, `MinDistance`, `MaxDistance`, `MaxDistanceRelativeScale`, `Spread`, `Distribution`, `IgnoreBackfaceSecondary`, `FilterMethodSecondary`; AO also `Attenuation`, `GroundPlane`, `GroundOffset` |
| Curvature | `NbSecondary`, `SamplingRadius`, `MaxDistanceRelativeScale`, `AutoMinMax`, `TonemappingBounds`; `CurvatureMethod` FromMesh / FromNormalMap |
| Position | `Mode`, `Axis`, `Normalization`, `NormalizationScale` |
| Thickness / Height | `NbSecondary`, distances, `Spread`, `Distribution`, `MaximizeRange`; Height also `Divisor` |
| ID | `ColorSource` (Vertex Color, Material Color, File ID, Mesh ID/Polygroup), `ColorGenerator` (Random, Hue shift, Grayscale) |

All key names, labels, widget types, enum labels and ranges are taken from the documented discovery API (`BakingParameters.common().keys()`, `baker(usage).keys()`, `Property.label()/widget_type()/enum_values()/properties()` — `REFERENCE\resources\python-doc\uzpainter\baking.html`, `properties.html`) run on a fresh reference project in Phase 0, and from the vendor's public mesh-map settings pages; the historical catalogue in `03-baking.md` §3 is historical context, not an implementation input (`docs/licensing-and-clean-room.md`). Baker algorithms are UzPainter's own, written from public ray-casting literature and calibrated black-box. **Defaults** are captured in Phase 0 through the documented API (`Property.value()` for every key of `common()` and `baker(usage)` on a fresh reference program 12.1.0 project, recorded again with each oracle envelope, decision 037); that capture is a private oracle record, kept in the private store with only its hash in the repository (`14-parity-testing.md` §6). The default table UzPainter ships (`assets/defaults/baking.json`) is authored by UzmiGames, never generated from the capture: each entry records its provenance (the public page that states the value, or the hash of the private observation it must equal) and is checked against the capture in a local run on the owner's machine (decision 028). Enum integers are taken from the reference program's `enum_values()` labels, never guessed.

The table is `assets/defaults/baking.json` (decision 323).
- **What it holds.** For `common()` and every baker, each key with its name, short name, label, widget type, value type, enum values, range and default. Each entry cites the reference program 12.1.5 record by SHA-256.
- **How the model reads it.** `src/bake/baking_parameters.*` embeds the table and builds `Property` from it.
- **Observed initialization.** The reference program 12.2.0 declares no `defaultValue` for `OutputSize` or `TonemappingBounds`; the authored table keeps those defaults null. Nine controlled captures establish a separate initial Curvature range `(-1.0, 1.0)` and initial `OutputSize` at square project-creation resolutions 256, 512, 1024 and 2048: `(8, 8)`, `(9, 9)`, `(10, 10)` and `(11, 11)`. The project stores that initial size once; later square or rectangular texture-set resizing and save/reopen retain it. Explicit values override initialization. Each rule cites the private baseline and control records in `initial_observations`.
- **What the model refuses.** `Property.properties()` raises `NotYetSupported`: the reference program's meta properties carry its descriptive text, which is not reproduced. Unset `OutputSize` at unobserved creation resolutions (or a standalone model with no creation context) and values outside a key's range also raise `NotYetSupported`. No initialization rule is extrapolated to other resolutions or post-bake Curvature bounds.
- **The local check.** `python -m tools.bake.bake_defaults check [--model <dump>]` compares the table with the record in the private store, read only. With `--model`, it also compares the native model's dump (`uzp-baking-project-tests catalog`) with the table. `tests/bake/test_bake_defaults.py` and `tests/bake/test_baking_project.py` run both.
- **The Python surface.** `uzpainter.baking.BakingParameters` and `properties.Property` bind the model (`src/python/bind_baking.cpp`, `python/uzpainter_facade/baking.py`): `from_texture_set`, `common()`, `baker(usage)`, `set()`, the `Property` getters and the texture set's stored baking state (enabled bakers, whether the set is baked; decision 433). The refusals above hold there too, and the bake and the link groups stay release gaps (phase3.5_embree-bakers). `tests/python/test_pyapi_baking.py` replays the Tier 0 golden through the recorder's own reference-side code and compares every captured field exactly, the refused ones named (item 3.1).

## 3. Semantics

- Cage: custom cage mesh, or distance-based frontal/rear distances (absolute or relative to the bounding box); `Automatic` cage is a release gap until its behaviour is established against the reference program (capability manifest `bake_async` @ `cage-mode:automatic`). The box size a relative distance is a fraction of is not recorded, so a relative bake is refused unless the request names it (`relative-to-bounding-box`; decisions 311 and 323).
- Match by name with the three suffixes; `LowAsHigh` bakes the low onto itself.
- Antialiasing: `SubSampling` supersamples per texel and averages — explicit coverage accumulation, not MSAA.
- Dilation: `DilationWidth` texels with optional diffusion, applied to the baked map only (the RAW map is kept); diffusion is refused until a recording settles it (`apply-diffusion`; decision 323).
- Curvature normalisation: `AutoMinMax` computes bounds over the set; the **effective** bounds are recorded in the binding so a re-bake or a linked set can reuse them (lesson `A3D\...\00-Corpo\report.json → painting_v6.rebake_mesh_maps.curvatura_membros`).
- Units: distances follow the project's unit rule (`12-mesh-import.md` §3) and are recorded with the map.
- Normal baker: tangent space from the texturing mesh's MikkTSpace frame with the project's `TangentSpace` mode; output convention per `NormalMapFormat`; the convention fixture of `14-parity-testing.md` §2 is a prerequisite.
- Linked groups: `set_linked_group`, `set_linked_group_common_parameters`, `unlink_all*`, `get_link_group*`, `get_linked_texture_sets*` as the reference program; a settings change is one transaction across every linked set.

### 3.1 Project persistence of linked parameters

`src/bake/baking_project.h` connects the supported Common/Detail and AO parameter
model to the project document. `LoadBakingSession(project)` creates an independent
session; `StoreBakingSession(session, project)` stores all sets together.
`EditBakingSession(edit, callback)` operates on a transaction's private project,
and `ExecuteBakingSession(document, request, callback)` uses the document's normal
admission, revision and commit-sink rules. The document remains the source of
truth: a refused request, invalid parameter or failed commit publishes no settings
or link changes. A replay does not invoke the callback again.

Each texture set keeps explicit values in `bake_settings.common`, `detail` and
`per_baker.AO`. The UzPainter-owned `bake_settings.linked_groups` extension stores
`{common: [texture_set_id, ...], per_baker: {AO: [texture_set_id, ...]}}`.
Membership uses persistent texture-set IDs, never display names. Every set stores
the same group declaration; empty arrays explicitly mean unlinked. Unknown fields
outside this owned extension remain intact.

Loading first validates every set independently, then checks the complete group
declarations and equality of the values being shared, and only then links the
session. Missing members, repeated IDs, inconsistent declarations or values, and
unsupported groups are refused without changing the project. This prevents the
last loaded member from silently overwriting another member's settings. If every
set lacks the extension, the legacy common-group default applies, provided the
common/detail values agree. Partial presence is invalid. Explicitly unlinked
projects stay unlinked after save and reopen.

This persistence contract does not establish the reference program's unrecorded property types,
defaults, enum integers or regrouping rules. Those refusals and each remaining
baker's ownership continue to apply.

### 3.2 Native Normal calculation

The CPU request accepts `Normal`, `AO`, or both, with the geometry maps of §3.3. For `Normal`, it interpolates the
high mesh's authored corner normals at the primary hit, normalizes that vector,
and expresses it through the inverse of the low mesh's interpolated MikkTSpace
frame. The frame is not orthonormalized. `normal.tangent_space` selects
`PerVertex` (the default from decision 031) or `PerFragment`. `LowParts` computes
MikkTSpace over the complete source object before selecting its material; the
result keeps one tangent and sign per triangle corner. A direct native `BakeMesh`
without tangents is treated as one complete object and computes them before the
job starts. Singular or non-finite frames fail the job without a result.

`normal_raw` and `normal` contain interleaved RGB16 codes. Each OpenGL component
uses the Phase 0 prototype's float32 operation order:
`e = clamp(n * 0.5f + 0.5f, 0, 1); code = floor(e * 65535.0f + 0.5f)`.
`normal.format = DirectX` complements the encoded green code, `65535 - G`,
including the neutral value `32768 -> 32767`. Negative Z remains negative;
misses, hidden texels and back-face hits keep zero codes and their separate
classification. No neutral fill or repair is implicit.

Texel samples follow decision 408's rasterisation of the low UV triangles, as the reference program's Normal
bakes do (phase3.2_baker-normal, the hemisphere goldens): each UV vertex goes through float32
device coordinates and is rounded to the nearest 1/256 texel, a sample on a shared edge belongs to
the triangle whose edge is a top-left edge, and the sample's barycentric weights are those of the
snapped texel-space triangle; overlapping islands keep the lowest (part, triangle). With
`SmoothNormals` ("Average normals", the reference program's default on), the distance-based primary ray starts
and runs along the interpolated averaged normal: at each low vertex, the normalised sum of the
distinct normals of the part's vertices at that position. The frame still uses the authored
normals. On the bevelled cube's hard-edged faces this reaches the chamfers exactly where the reference program's
bake does; a custom cage's rays are unchanged.

This native domain requires `SubSampling = 1`, `DilationWidth = 0` and identity
transforms on imported low objects. Normal supersample reduction, padding and
transformed frames require further evidence; requests outside this domain are
refused before a job starts. Existing cage, diffusion and relative-distance
refusals remain. A Normal-only request ignores AO settings, casts no secondary
rays and leaves AO maps empty. A combined request shares primary hits and retains
the AO calculation.

AO-only canonical results retain `UZPBAKE3`; results containing Normal use
`UZPBAKE4` with usage and normal configuration metadata. Thread counts remain
outside the canonical bytes. Both usages remain `pending-evidence`, owned by
`phase3.4_baker-ao` and `phase3.2_baker-normal` respectively. This native calculation
does not expose baking through Python/MCP, establish unrecorded defaults or
certify reference equality. Phase 0's calibrated residual of up to one RGB16 code
does not satisfy the Tier 2b equality gate.

### 3.3 Native geometry maps

Decisions 337 and 341 add geometry maps to the CPU request, on the same primary hits as AO and Normal.
Each map has its own file in `src/bake/` and its own owner task. The rules they share:
- A parameter value whose label names one computation on the bake mesh's data is implemented.
  Any other value is refused before a job starts, with `NotYetSupported` naming the owner task.
- `SubSampling` above 1 and `DilationWidth` above 0 are refused: the resolve and padding rules of
  these maps are not recorded.
- Non-hit texels hold zero and keep their class. Nothing is filled.
- Combined with AO or Normal, a map shares the primary hits and leaves the other maps' bytes
  unchanged.
- In the canonical bytes, each map present follows the distance record as a tagged block. A result
  without these maps keeps its `UZPBAKE3`/`UZPBAKE4` bytes.

**WorldSpaceNormal** (`world_normal_baker.*`, phase3.4_baker-world-space-normal). The map holds the
high mesh's interpolated corner normal at the hit, normalised in double. The frame is the meshes'
scene frame (object transforms applied, normals through the inverse transpose). With `LowAsHigh`,
the normal is the low mesh's own. `world_normal` stores float32 xyz, signed and unencoded: the reference program's
channel format and value mapping wait on the Tier 2b goldens. Block tag: `WSN1`.

**Position** (`position_baker.*`, phase3.4_baker-position). The map holds the high surface point at
the hit, in the same frame. All axis writes xyz; One axis writes the coordinate on `Axis`.
`Normalization` None writes centimetres (mesh units times `scale_to_internal`); with no bounds,
`NormalizationScale` has no effect. BBox and BSphere, the reference program's default, are refused: their bounds
and mapping are not recorded. `position` is float32 and unclamped. `PositionNormalizationRecord`
holds the applied normalisation, and `PositionNormalizationJson` gives it as the binding's
`baked.effective_normalization`. Block tag: `POS1`. Position's parameter values are stored per
texture set (`StoresBakerValues`) in `bake_settings.per_baker.Position`, with no link group.

**ID** (`id_baker.*`, phase3.4_baker-id). With `ColorSource` Mesh ID / Polygroup, a hit texel's
label is the index of the high mesh it hit plus one, in request order (`LowAsHigh`: the low part).
`id_labels` is uint16, 0 off hits, and `id_label_meshes` names the meshes in label order. Block tag:
`IDM1`. Vertex color, Material color (the reference program's default), File ID and Submesh are refused: the bake
mesh carries no such input, or nothing recorded describes it. Every `ColorGenerator` is refused too,
because the colour the reference program gives a label is not recorded. So no colour map exists yet: a request
without a generator bakes the labels only, and a request made from parameters always names one. ID's
values are stored per texture set in `bake_settings.per_baker.ID`, with no link group.

**Opacity** (`opacity_baker.*`, phase3.4_baker-opacity, decision 341). The map holds the opacity of
the high surface at the hit. A bake mesh carries no transparency input, so a hit is 1 and every
other texel 0 with its class. `opacity` is float32 in [0, 1], unencoded: the reference program's channel format
waits on the Tier 2b goldens. Opacity has no parameters. Block tag: `OPA1`.

**Height** (`height_baker.*`, phase3.4_baker-height, decision 341). The map holds the signed distance
from the low surface to the high surface along the primary ray, positive where the high surface lies
in front of the low one (towards the ray's origin), in centimetres (mesh units times
`scale_to_internal`). Every `MaximizeRange` value is refused, the reference program's default "Relative to low
mesh (per UV tile)" included: how each maps a signed distance to a value, and how `Divisor` composes
with it, are not recorded. So only a request without a normalisation bakes, an evidence request no
parameter makes; `Divisor` is recorded and not applied. `height_map` is float32 and unclamped.
`HeightNormalizationRecord` holds what was applied, and `HeightNormalizationJson` gives it as the
binding's `baked.effective_normalization`. Block tag: `HGT1`. Height's values are stored per texture
set in `bake_settings.per_baker.Height`, with no link group. The reference program's Height has no secondary-ray
keys (decision 323's record), so none is read.

**Thickness** (`thickness_baker.*`, phase3.4_baker-thickness, decision 341). At each hit, `NbSecondary`
rays are cast inward from the high point, over the hemisphere opposite the high normal by
`Distribution`, from `MinDistance` to `MaxDistance` (absolute, or relative to the bounding box under
decision 311's rule). The samples are decision 302's. The baker keeps the per-ray evidence: each ray's
class (escaped, front, back face, its own triangle; `NotCast` off hits) in `thickness_ray_class` and
its hit distance in centimetres in `thickness_ray_distance`. No per-texel thickness is computed: how
the ray distances combine is not recorded. So every `MaximizeRange` value is refused, the reference program's
default "Relative to min/max (per UV tile)" included, and only a request without a normalisation
bakes. `Spread` other than 180 and `FilterMethodSecondary` other than Always are refused as for AO.
The evidence is bounded at 2^26 rays. `ThicknessRecord` holds the settings, the effective distances
and the ray totals (apart from AO's); `ThicknessRecordJson` gives it for the binding. Block tag:
`THK1`. Thickness's values are stored per texture set in `bake_settings.per_baker.Thickness`, with
no link group.

Parity is `pending-evidence` for every map. Outside a production project (§3.4) none of these maps is
published.

### 3.4 Production mesh maps (decision 434)

A project of the production profile (`uzp-production-1`, decision 433; `src/evaluator/PRODUCTION.md`)
bakes the seven maps a creature needs with rules of UzPainter's own (`src/bake/production_maps.*`),
because no recording says what the reference program's bakers do there. The rays, the samples and the matching are
those of §3.3; an exact project never reaches the rules and keeps every refusal. The conventions are
the ones UzPainter's masks and generators read (`src/procedural/generators.h`), and the ones of
`bake.maps`, UzmiGames' own Toolbox operation, which the pipeline's accepted creatures were painted with.

| Usage | File | Value (code = round(max x value)) |
|---|---|---|
| Normal | RGB16 | §3.2's tangent normal in the project's convention; flat where the rays missed |
| AO | L16 | §3.3's; 1 where the rays missed |
| ID | RGB8 | the high material's diffuse colour in an FBX, its base colour factor in a glTF (decision 433); black where the rays missed |
| WorldSpaceNormal | RGB16 | 0.5 n + 0.5 of the high normal, scene axes |
| Position | RGB16 | each axis of the high point over the box of `NormalizationScale`, 0 at the lower face, 1 at the upper; BSphere: over the sphere around that box |
| Curvature | L16 | 0.5 flat, above convex, below concave. `NbSecondary` probes on the circle of `SamplingRadius` r around the hit give the mean height s over the tangent plane; k r = -2 s / r; the value is 0.5 + 0.5 clamp(k r / b, -1, 1) |
| Thickness | L16 | `NbSecondary` rays in the cone of full angle `Spread` around the inward normal; the mean of their distances over `MaxDistance`, a ray that meets nothing counting as the maximum: thick is bright |

- **Bounds.** `AutoMinMax` takes b from the 99th percentile of |k r| over the hits (at least 0.05);
  otherwise b is `TonemappingBounds`, which must be symmetric. `MaximizeRange` "Relative to ray
  distances" keeps the ratio; "Relative to min/max" stretches it over the set's hits. The bounds, the
  box and the distances applied are in the binding's `effective_normalization`.
- **Refused still**: Position `Normalization` None and Thickness `MaximizeRange` None (a distance in
  centimetres has no 16-bit code), asymmetric Curvature bounds, `ApplyDiffusion`, the Automatic cage,
  Height, BentNormals and Opacity.
- **`SubSampling` and `DilationWidth`** apply to every map: means over the hit sub-samples and over the
  valued neighbours, the normals as unit vectors (`dilation.*`).
- **Centimetres.** With `RelativeScale` or `MaxDistanceRelativeScale` False a distance is in
  centimetres, whatever the unit of the mesh file: the import records how many centimetres one mesh
  unit is. The reference program's ranges are fractions of the box, so a production project accepts a distance
  above them (MaxHeight, MaxDepth, MinDistance, MaxDistance, SamplingRadius); the bake then refuses
  such a number (`ValueError`) while its switch is still True.
  AO's `MinDistance` keeps its stored default, 1e-5, which then means 0.1 micrometre: some rays meet the
  facet beside their origin and the map darkens slightly. A creature script gives 1e-4 (1 micrometre).
- **A rear distance that is too short looks like a hole.** Where the high lies further behind the low than
  `MaxDepth`, as under thin plates, the ray ends before the surface. The miss picture shows it. A ray passes
  through back faces while `IgnoreBackface` is True, the default; with it False they count as misses.
- **Turned objects.** The low's tangent frames are carried into the scene with their object, so a file
  whose objects are rotated (every Blender export) bakes. The exact profiles refuse it (§3.2).
- **Memory and time.** Curvature and Thickness reduce their rays to one float per texel as each tile
  is cast, so nothing grows with `NbSecondary`.
- **Where the rays are cast.** On the graphics card when the program runs on DX12 (its default) and the
  card has inline ray queries; on the processor (Embree) with `--gpu-backend vulkan`, without such a card,
  when the high does not fit in its memory, and again from the start when the card fails during the
  bake. The threads find the texels' rays and take what they met, a band of at most 2^19 sub-samples at a time
  (`BakeBands`); the kernels (`src/bake/shaders/bake_rays.hlsl`) use the same samples, distances and
  rules. The receipt says which it was: `tools.backend` is `dx12_rt`, with the card and its driver in
  `isa_or_gpu`, or `embree`. The processor's bytes are what they were. The card intersects in its own
  arithmetic, so a few texels at edges differ: over two props and a character the mean difference of
  every map is at most 0.004 of an 8-bit step, at most 0.1 % of the texels differ by more than one step,
  and Normal, WorldSpaceNormal and ID are the same. An AO hit nearer than 2^-20 of the origin's largest coordinate
  does not count on the card: below it single precision cannot tell a facet from the one the ray leaves,
  and `MinDistance` at its default darkened 10 % of a test creature's texels. AO and Curvature of a prop
  at 4096 went from 215 s of processor time to 36 s, and from 45 s of waiting to 20 s.
- **What the next map does not repeat.** A script that bakes one map at a time and exports it asks for the
  same inputs every time, so a session keeps the last ones. The low mesh as parsed and certified
  (`mesh::SharedMesh`, shared with the export) and the parts and high meshes of the bake
  (`src/bake/job_inputs.cpp`; the high up to 1 GiB) are used again when the files have the same bytes: they are read
  and hashed at every bake, so a file changed on disk is baked as it is now. A mesh with files beside
  it (a glTF's buffers) is read again every time. A map's PNG is compressed once: the RAW map of a bake
  without dilation is the map itself, and the export that writes the map as it was baked takes the
  file made for the project (`exporter::EncodePngKept`, 256 MiB at most). No byte of a map, a
  receipt or an export changes.
- **Several distances in one bake.** `BakeRequest::further` lists longer rays for the texels whose shorter ones met
  nothing, and `BakeRequest::regions` says on which materials those count (`src/bake/ray_reach.h`). Only
  `UzPainter.exe bake` asks for them (`src/bake/BAKE.md`), a command that bakes the maps of a plan without a project;
  no parameter of a project does. A pass over the primary rays alone picks each texel's distance; the bake then
  casts it as it always did, so a bake of one distance has the bytes it had.
- **Misses.** A texel none of whose rays hit holds the value of the table, or the low surface's own
  (WorldSpaceNormal, Position), 0.5 (Curvature) or 0 (Thickness); it is never filled from its
  neighbours. It counts in `fallback_texels`, so the evidence says `contains_fallback`. The receipt's
  `misses {texels, image}` holds their number and the hash of their picture (8-bit grey, 255 on a
  miss), stored in the project beside the maps. Scripts read them with
  `uzpainter_native.baking.misses(texture_set)` and `save_miss_image(texture_set, usage, path)`.
- **Never certified.** The receipt lists every usage under `uncertified` with the rule used, and the
  export receipts list the maps as decision 433 does. Nothing becomes `supported`.
- **Tests.** The native cases `production_*` (`tests/bake/production_bake_cases.h`) and
  `tests/python/test_production_bake.py`; `tests/python/test_bake_on_card.py` bakes one creature both ways;
  `tests/python/test_bake_plan.py` covers the command.

## 4. Outputs and evidence

Per bake and usage: the **compatible map** (what the reference program would produce) plus evidence maps that never alter it: `raw` (before dilation), `hit` (straight / cage hit), `coverage` (texel centre, conservative used surface), `miss` (used-surface texels without a hit), `extension` (dilated texels), per-class counts and the per-part Z<0 statistics the pipeline asks for (`docs/analysis/assets3d-pipeline/07-lessons-and-pitfalls.md` §3). AO reports misses from hit evidence, distinct from real holes, hidden surfaces and low AO (BAK-04); a second pass with wider distances applied only to missed texels is a documented option.

**Bake receipt (BAK-07).** Every bake writes a `BakeReceipt`; its accounting is a tested contract, not only a schema:

```
BakeReceipt { job_id, texture_set, input_revision, status, settings_hash,
  tools  {baker_version, backend: embree|dx12_rt|vulkan_rt, backend_version, isa_or_gpu, build_hash},
  inputs {low_mesh_hashes, parts[] {name, high_meshes[] sha256, cage: sha256 | {frontal, rear, relative}}, hidden_mask sha256?},
  usages[] { usage, map sha256, raw sha256,
    coverage     {centre_texels, conservative_texels},
    used_surface {hit_straight, hit_cage, miss, hidden, ring_extended, ring_no_hit_neighbour, repaired},
    fallback_texels, padding_texels, changed_used_texels, surface_modified,
    fidelity_evidence: used_surface_as_baked | contains_fallback | diagnostic_only,
    parts[] {name, hits, misses, z_negative_texels}, effective_normalization } }
```

The used surface is the conservative coverage. Its seven classes are disjoint and sum to `coverage.conservative_texels` — the conservation rule of the pipeline's `used_surface_summary` (`A3D\Pipeline\painting\bake_normal_pair.py`): straight and cage hits, centre misses, hidden texels (only with a hidden mask), ring texels filled from neighbouring hits, ring texels without a hit neighbour, and repaired texels. `fallback_texels` counts used texels set to a neutral value, which happens only when the request enables a fallback; the compatible map otherwise keeps the reference program's behaviour. `padding_texels` lie outside the used surface; `changed_used_texels` counts used texels that differ from RAW. UzPainter never repairs on its own; a low normal Z is reported as an inspection signal, never used to replace values. Tests: analytic fixtures (plane, sphere, bevelled cube with highs, a part with a buried face) with known expected counts per class; the test asserts the exact counts and the conservation identity, not only JSON validity.

Publication is atomic per `(texture set, input revision)`: either all enabled usages are bound with provenance (`03-project-model.md` §4) and the receipt is stored with them, or the job fails/cancels with no partial authoritative bake; evidence maps are stored under `cache/` and are regenerable.

### 4.1 Native evidence, receipt and publication (decision 347)

Three files implement this section on the CPU baker (phase3.3_baker-evidence-publication). They are native only: Python and MCP do not reach them yet, and every usage stays `pending-evidence`.

**Accounting** (`bake_accounting.*`).
- **The used surface.** A texel is used when its open square overlaps the interior of a low UV triangle with nonzero UV area. The baker records it in `BakeResult::used_surface`. Every sampled texel is in it; the other used texels are the ring.
- **The seven classes,** counted per usage:
  - `hit_straight`, `hit_cage`;
  - `miss`: centre misses and back-face hits;
  - `hidden`: the `Hidden` class;
  - `ring_extended`: ring texels that AO's dilation wrote (`BakeResult::extension`);
  - `ring_no_hit_neighbour`: ring texels the map holds no value for, whatever the mask says;
  - `repaired`: always 0.
- **The other counts.**
  - `padding_texels`: texels outside the used surface.
  - `changed_used_texels`: used texels whose map differs from RAW. A ring extension counts here, but it is not a modification: `surface_modified` means a fallback or a repair.
  - `parts[]`: counts per low part, by the part of each texel's first covered sub-sample. `z_negative_texels` (Normal only) counts hit texels whose RAW blue code is below 32768.
- **The neutral fallback.** `BakeRequest::neutral_fallback` is off by default and Normal-only: it is refused with any other usage. It sets the used Normal texels without a hit to the flat normal (32768, 32768 or DirectX 32767, 65535). RAW is kept, and `fallback_texels` counts the texels it set.
- **`fidelity_evidence`.** `diagnostic_only` for a diagnostic bake or a repair; `contains_fallback` when a fallback texel exists; otherwise `used_surface_as_baked`.
- **Evidence files.** `EvidenceFiles` gives, per usage, `map`, `raw` (none for Thickness), `hit`, `coverage`, `miss` and `extension`, under `cache/bake/<key>/<Usage>/`. Integer maps are PNG files; float32 maps use the `UZPF32` evidence container. `WriteEvidence` writes them under a root. They are a pure function of the request and the result, so they regenerate byte for byte.

**Receipt** (`bake_receipt.*`).
- `BuildReceipt` fills every field above, the result-record header and `parity_status`.
- The mesh hashes are content hashes of the bake meshes. The caller's header `resource_hashes` names the files the meshes came from.
- `settings_hash` is the SHA-256 of `SettingsJson`: every output-determining setting, not the meshes, the mask or the thread count.

**Publication** (`bake_publication.*`). `PublishBake` runs one document transaction, and everything below is checked before any change:
- `input_revision` is the document's current revision in decimal: a stale bake is refused;
- the set's resolution is the output size: resampling is not established;
- Normal's format and tangent space are the project's;
- the result is not diagnostic;
- every usage has a bindable map. In an exact project only AO (L16 PNG) and Normal (RGB16 PNG) do. The float maps have no established channel format (decisions 337 and 341), ID has no colour map and Thickness no per-texel value, so each is refused (`NotYetSupported`, naming its owner task). A production project binds the seven maps of §3.4.

Then the transaction stages the maps and the receipt and adds their resource entries. It binds each usage with `baked {...}` provenance, whose `extra` holds `receipt`, `job_id`, `fidelity_evidence` and `parity_status`. A refusal, a failure or a commit-sink error commits nothing.

**Tests.** `tests/bake/receipt_bake_cases.h` holds seven native cases. They check exact per-class counts and the conservation identity on an off-boundary plane, a cube-sphere, the bevelled cube with highs and a part with a buried face. They also check the receipt's fields and hashes, regeneration of the evidence, and all-or-nothing publication.

## 5. External mesh maps

`project.create(mesh, mesh_map_file_paths=[…])` and `TextureSet.set_mesh_map_resource(usage, resource)` accept 16-bit PNG/EXR maps (geometry-only OpenGL normal, AO, curvature, WSN, position, thickness as produced by `A3D\Pipeline\painting\bake_normal_pair.py` and `garment_blender_io.py`); original bytes and declared role/convention/units are kept (BAK-01). Generators bind by usage regardless of origin. External maps are the migration reference for the Assets3D corpus; they never certify native bake parity.

## 6. Job model

`bake_async(texture_set) → StopSource` and `bake_selected_textures_async()` in the facade over a native `Job` with id, progress, `cancel()`, terminal status `Success | Cancel | Fail` and per-baker error detail. Events `BakingProcessAboutToStart(stop_source)`, `BakingProcessProgress(progress)`, `BakingProcessEnded(status)` are dispatched on the Python dispatcher thread; `project.is_busy()` is true while the job runs. Cancellation is acknowledged immediately and the receipt states whether the bake stopped before or after publication.

### 6.1 Native bake jobs (decision 355)

- **The job** (`src/bake/job.h`). `BakeJob::Start` starts every set's baker job at once, so every refusal comes before any work. Progress is the mean of the sets' tile fractions. `cancel()` is acknowledged at once and checked at tile boundaries. The publisher runs once, after every set baked, and binds them all in one transaction (`PublishInto`) or nothing. The report holds the terminal status, `stopped` (`before_publication` or `after_publication`) and one detail per (set, usage): `published`, `failed`, `refused`, `not_published` or `cancelled`, with the error.
- **Inputs** (`job_inputs.h`). The stored mesh, re-derived and split by the set's material; the `HipolyMesh` and `CageMesh` files; `RequestFromParameters`; the project's Normal convention. The usages are the caller's or the set's enabled bakers. A usage no binding can hold, and CageMode Automatic, are refused before any work.
- **Parity at the publication** (`job_session.h`). Each set's receipt is built, and a usage whose `parity_status` is not `supported` is refused before any change (decision 001). Every usage is `pending-evidence` today, so a session bake bakes, ends `Fail` with each baker `refused`, and binds nothing, except in a production project (decision 433), whose bindings keep the status in their provenance.
- **Python.** `uzpainter_native.baking.bake_async(name, usages=None)` and `bake_selected_textures_async(usages=None)` return the `jobs.Job` (kind `bake`). The facade's `bake_async` and `bake_selected_textures_async` raise every refusal before any event. Then they deliver `BakingProcessAboutToStart(stop_source)` and `BusyStatusChanged(True)` during the call. A follower delivers `BakingProcessProgress`, `BakingProcessEnded(status)` and `BusyStatusChanged(False)` on the dispatcher thread. The busy order follows the recorded export and awaits the bake probe.
- **MCP.** `bake_start {sets?, usages?, wait?}` is a long job tool whose commit point is the publication. `job_cancel` stops it at once (`stopped: before_commit`); a killed worker leaves it `interrupted`, resolved from the operation rows.
- **Tests.** The native cases `bake_job_*` cover success, cancellation before and after publication, a baker failing on one usage, a cast failure and a refused publication. `tests/python/test_pyapi_baking.py` covers the event order, `is_busy` and the stop source. `tests/supervisor/test_supervisor_bake.py` covers MCP cancellation, the worker kill and the unavailable GPU backend, all with Python disabled.

## 7. Parity (Tier 2b)

Reference: the reference program's CPU bakers (the vendor records CPU/GPU AO differences, the reference program 12.0 release notes cited in `docs/analysis/reviews/technology-options-astra-review.md` finding 1); the backend used is recorded in every golden. Fixtures: analytic (plane, sphere, bevelled cube with highs), the wand and hat low/high/cage pairs; compare `hit`/coverage first, then maps; repeat across thread counts and ISAs. Equality is the gate; an unreachable channel is a release gap or an owner exception.
