# 05 — Procedural content

Implements D4 (`05-resolution.md`; the legal route was decided by the owner on 2026-10-10: clean room, Apache-2.0, no vendor content — `docs/licensing-and-clean-room.md`). Requirements: MAT-02, MAT-03, MAT-04, LAY-11, RES-04, ARC-05, CLR-01…06 (`docs/prd.md`). Owner answers applied: Q1 (decision 017: exact equality, divergence only through an owner-approved exception) and Q5 (decision 019: milestones named by proven scope, gaps visible); publication rule per Astra F01 (§3).

## 1. The problem

The reference program's generators, filters, grunges, materials, smart masks and smart materials are `.sbsar` graphs executed by the vendor's proprietary engine shipped with the reference program. UzPainter cannot execute `.sbsar` files and will not link, bundle or depend on any vendor binary. The locked bracer recipe and the body and hat stacks depend on these assets (`A3D\...\22-Bracal-Direito\report.json → leather_family_recipe_r9`, `00-Corpo\report.json → painting_v3`, `10-Chapeu\report.json → painter_recipe`). A licensed graph runtime adapter and shipping reference-derived captures were considered and rejected by the owner (decision 002).

## 2. Backend seam

```cpp
struct ProceduralRequest { AssetId asset; Version version; Params params; Preset preset; ImageInputs inputs /* mesh maps, anchors, bitmaps by hash */;
                           uint32 resolution; ChannelFormat format; ColorSpace space; TileRect tile; uint64 seed; };
struct IProceduralBackend { virtual ParityStatus status(AssetId, Version) = 0;   // exact | calibrated{metric} | unavailable
                            virtual bool canEvaluate(const ProceduralRequest&) = 0;
                            virtual Future<Raster> evaluate(const ProceduralRequest&) = 0; };
```

Backends, tried in this order per asset: `SnapshotBackend` (frozen per-project snapshots), `HlslBackend` (certified UzPainter resource families). `HlslBackend.canEvaluate` is true only inside the asset's certified editable domain (§6). An asset with no backend able to serve the request raises `UnsupportedProcedural{asset, reason}` before any mutation; it never substitutes a visually similar asset. There is no vendor runtime adapter behind this seam, and none is reserved (decision 002).

## 3. Certified resource families (`HlslBackend`)

UzPainter's own implementations, written from public literature (procedural noise: Perlin 1985/2002, simplex and Worley noise, fBm; edge/cavity detection from curvature and ambient-occlusion maps; standard morphological and blur operators) and the parameter semantics the vendor documents publicly for its generators (names, ranges, labels discovered through the `Property` API), then calibrated black-box against reference outputs recorded as private oracles. Each family ships with a provenance record (public sources, author, calibration corpus id, held-out corpus id, certified editable domain, residuals; §6). Initial corpus, from the recipes in `docs/analysis/assets3d-pipeline/04-painting-recipes-and-materials.md`:

| Family | Reference assets to reproduce (names used as compatibility aliases) | Inputs |
|---|---|---|
| Mesh-map generators | Mask Builder (Legacy), Mask Editor, Metal Edge Wear, Dirt, Curvature, Position, World Space Normals, Ambient Occlusion generators | AO, curvature, position, WSN, thickness mesh maps; parameters |
| Filters | Sharpen (hat v8), grayscale conversion, Levels (native effect), Blur (the Tier 0 `effect-order` golden; decision 069) | layer content |
| Grunges and noises | the grunge, dirt, spots, scratches, rust, humidity and cracks procedurals the body and hat recipes reference; `fabric_linen` | tiling, seed, parameters |
| Materials | felt, leather grain, burlap, leather pattern | parameters, physical size |
| Smart masks | Dirt Cavities, Edge Dirty Cracks, Edges Uber, Ground Dirt, Dust Dirty, Occlusion Strong | expand to generator/levels/fill effect lists; the observed structures stay private (publication rule below) |
| Smart materials | Leather Damaged, Bronze Armor, the recorded forged-iron recipe | expand to groups referencing the families above; the observed structures stay private (publication rule below) |

Smart masks and smart materials are *structures* of layers and effects. **Publication rule:** public smart presets are independently designed UzmiGames recipes expressed in the documented layer/effect model. Vendor preset trees, parameter collections and serialized readbacks obtained during observation (inserting a preset in a scratch project and reading it back with `get_root_layer_nodes`, `content_effects`, `mask_effects`, `get_source`, `get_parameters`) remain private oracle or per-project migration data (`14-parity-testing.md` §6); changing their format or names does not qualify them for publication. Each shipped recipe records independently authored provenance, including a provenance record for every family and resource it uses, and passes output-parity tests: the same recipe rebuilt in the reference program through the documented API produces equal outputs (Tier 2a). The reference program's asset names are kept only in an internal compatibility alias table so existing scripts resolve them (`resource.search`). On the owner's machine an alias resolves to the private observed structure for migration and testing; where none is available it raises `UnsupportedProcedural{asset, reason: "private preset unavailable"}`. It never substitutes a UzmiGames recipe, which would be an art change (§5).

**As built, portable smart presets (decision 438, `src/python/smart_preset.h`).** A group or a layer's mask is written as a folder and inserted in another project as ordinary, editable nodes (LAY-11).
- **Folder:** `smart-preset.json`, canonical JSON of schema `uzpainter/smart-preset/1`, and `resources/<sha256>.<ext>`, one file per image it binds.
- **Recipe:** the nodes as the project recipe writes them, with uids renumbered in tree order. It has no path and no time, so the same group gives the same bytes. The digest of the recipe names the content.
- **`requires`:** the pinned assets, the channels, the colour management and the evaluator profile the author worked with, and the normal format when a normal image is bound.
- **Insertion:** in one transaction. Every resource is checked against its hash, and every node against the target project's own rules. What the project cannot evaluate raises `UnsupportedProcedural` and commits nothing: a preset is never adapted silently.
- **Provenance in the project:** the group (or each effect of a mask) carries `preset_ref {kind, asset, digest}`. Later edits keep it: it says where the nodes came from, not that they are unchanged.
- **Size:** a Triplanar scale counts repetitions over the mesh's longest side, so `keep_size` multiplies it by the ratio of the two meshes' sizes. The export takes the size from the mesh file, or from `extent_cm`: an OBJ has no unit, and one written in metres reads as centimetres. It is off by default, as the reference program's insert has no such option.
- **Slots:** a layer named `[slot <key>] <label>` whose mask is black and has no effect waits for a mask that only the target can give, such as the roots of its horns. The insertion takes one image per key and lists the slots still open, whose layers paint nothing.
- **Not carried:** painted planes, geometry masks and references to nodes outside the preset. The export refuses them.

The library ships beside the executable as `assets/procedural/`: one provenance record per pinned asset and the alias table. Its load refuses any record that breaks the clean room (licence, public sources, UzPainter name), and any alias to an asset that is not `exact`. A pin resolves only at its exact version. `resource.search` answers only from the library, and raises `UnsupportedProcedural` for a reference program name with no certified family (decision 324).

**As built, filters (`phase3.2_proc-filter-families`, decision 328, `src/procedural/filters.h`).**
- A filter reads one image input, `content`: the layer content at the filter's position. It must have the output's resolution, channels and colour space, and a mismatch is refused as outside the domain.
- Sharpen (Laplacian sharpening) and grayscale conversion (a weighted RGB sum) are HLSL families. Each kernel equals its CPU reference bit for bit on DX12.
- The Levels filter maps onto the native levels effect, with its Tier 0 semantics.
- A filter effect's source carries no resolution override (§7).
- The three domains are declared in `assets/procedural/` before calibration. None is certified, and no alias names them.
- Calibrated against the reference program 12.2.0 (decision 426, `docs/analysis/proc-filter-families/02-calibration-2026-11-10.md`). On a 16-bit bitmap content, the channel stores I(I(F(k))), the store `generator/occlusion@2` ends with.
  - Sharpen is the four-neighbour Laplacian on the content's 16-bit codes, written as a 16-bit code. It is exact except at exact midpoints between two codes.
  - The Levels filter is the native levels effect on F(k). It is exact on its calibration set, and differs by up to 32 ULP on one held-out gamma point.
  - Both are `calibrated`, and each residual is a candidate exception for the owner. Grayscale Conversion and Blur are not batched, because no recipe uses them.
  - All four filters stay release gaps (`phase3.3_procedural-families` items 2.10 to 2.12).

**As built, mesh-map generators (`phase3.2_proc-generator-families`, decision 329, `src/procedural/generators.h`).**
- A generator reads the texture set's mesh maps by usage (`AO`, `Curvature`, `Position`, `WorldSpaceNormal`, `Thickness`), never from its reference. A missing binding, a binding marked invalid, or an image that is absent or not the binding's size, channels or sample type fails evaluation loudly and names the map (§7). Every map has the output's resolution: nothing is resampled.
- Curvature, Position, World Space Normals and Ambient Occlusion shape one mesh-map signal with a boxstep and smoothstep. Dirt and Metal Edge Wear detect cavities or convex edges from curvature and AO, spread them by a disk dilation and break them up with fBm noise over the position map. Mask Builder (Legacy) shapes one source with a noise mask and growth; Mask Editor boxsteps a weighted sum of six mesh-map terms. Each kernel equals its CPU reference bit for bit on DX12.
- The eight domains are declared in `assets/procedural/` before calibration. None of these `@1` records is certified, and no alias names them.
- Ambient Occlusion is certified as `uzasset://generator/occlusion@2` (decision 424): the reference program's `ao_invert` and `global_invert`, float32 Raw AO and World Space Normals maps holding 16-bit codes, one UV tile, 1024 to 4096. With c the AO code, inverted (65535 - c) when exactly one invert is set, the texel is 1 - (1 - c / 65535), every step in float32. Its calibration and held-out sets are exact on every compared texel (decision 423 §1). The alias `s:starterassets u:generator n:Ambient Occlusion=` names it. An AO texel off the 16-bit codes fails evaluation loudly.

**As built, grunges and noises (`phase3.2_proc-grunge-families`, decision 331, `src/procedural/grunges.h`).**
- Seventeen assets `uzasset://grunge/<id>@1`, inventoried from the recipes (`docs/analysis/proc-grunge-families/01-asset-inventory.md`; its recorded parameter tables are private oracle pointers, outside the cleared scope).
- Each asset is a fixed configuration of six periodic pattern kinds over the primitive library: fBm, ridged fBm, spots, scratches, cracks (Worley F2 - F1) and a plain weave. Each takes a seed and UzPainter's own parameters. Every texture wraps seamlessly, and `tiling` repeats it a whole number of times.
- One kernel pass per asset, from a parameter block computed on the host. DX12 equals the CPU reference bit for bit.
- A recipe's projection scale belongs to the fill, not to the asset.
- A grunge is set as a fill's source, on a content channel or a mask fill, only after the seam admits it (`SetGrungeSource`). A request outside the domain is refused before any transaction.
- The domains are declared before calibration. None is certified, and no alias names them.
- Recorded against the reference program 12.2.0 (decision 427, `docs/analysis/proc-grunge-families/03-diagnostic-evidence-2026-11-10.md`). No grunge has a clean-room route to exact:
  - Four are fixed textures: seeds change nothing, or there is no seed. Exact equality would reproduce vendor content.
  - Thirteen follow the graph engine's seed, which no public source describes.
  - The owner chose the route on 2026-11-10 (decision 429, "snapshot-only"). The seventeen grunges and the Dirt, Metal Edge Wear and Mask Builder - Legacy generators that read them are served only from project-private snapshots of the user's own reference program (§4). Their UzPainter kernels never serve them, and their `@1` records stay `unavailable` with no alias. Without a matching snapshot the source is refused.

**As built, materials (`phase3.2_proc-material-families`, decision 334, `src/procedural/materials.h`).**
- Four assets `uzasset://material/{felt, burlap, leather-grain, leather-pattern}@1`. Each has six outputs, listed in its record: `basecolor`, `normal`, `roughness`, `metallic`, `height` and `ambient_occlusion`.
- A request names its output (`active_output`), and a joint rule ties its channels and colour space to that output. `output_mapping` reaches every output: one request per mapped channel, each admitted before the material source's transaction (§7).
- Felt (fibres over fBm clouds), burlap (a plain weave with twisted yarns), leather grain (domed Worley cells with grooves and pores) and leather pattern (creases, ridged wrinkles and grain), all periodic. The normal and the occlusion read the height of neighbouring texels in a second pass.
- The kernel functions are written once (`shaders/proc_materials.hlsli`), in a subset of HLSL that is also C++. DX12 equals the CPU reference bit for bit.
- Physical size: a record's `physical_size_cm` (`MaterialPhysicalSize`) or the custom size in centimetres (`CustomPhysicalSize`) sets how often the texture repeats. It follows the mesh's effective units (`12-mesh-import.md` §3) and the certificate's texel density, and the receipt records the units. The reference program's own rule is not discovered yet.
- The domains are declared before calibration. None is certified, and no alias names them.
- Surveyed against the reference program 12.2.0 (decision 432, `docs/analysis/proc-material-families/01-parameter-discovery.md`). No material has a clean-room route to exact:
  - Felt and leather grain are the starter graph materials `fabric_felt` and `leather_grain`. Burlap and leather pattern are the procedurals `weave_2` and `grunge_leather_damaged`, which the recipes reach through the Fabric Burlap and Leather Damaged smart materials. All four are seeded vendor graphs.
  - Decision 429's snapshot-only route applies to them. They are served only from project-private snapshots and refused without one. Their kernels never serve them, and their `@1` records stay `unavailable` with no alias.
  - The route cannot serve them yet. The capture holds no colour parameter, and only a material fill's Height composition is recorded. A material fill with any other active channel is refused. Captures run on the 128 px plane only, and the reference program's physical-size rule is not recorded. These gaps are `phase3.3_procedural-families` item 2.16.

Parity status per asset is `exact` (zero residual on every calibration and held-out case of §6) or `calibrated{max |Δ|, mean |Δ|, p99 |Δ|, corpus id}`, published by `uzpainter assets list --parity`. Under Q1 there is no preset tolerance: a calibrated asset passes only through an owner-approved, versioned exception in the register (`14-parity-testing.md` §5); without one it is a failure.

## 4. Frozen snapshots (`SnapshotBackend`)

A snapshot is a raster the user's own reference program produced for the user's own project, recorded through the documented export API with a full **signature**: `{asset id, asset version, effective parameters incl. defaults, preset, seed, output id, resolution, channel format, colour space, image inputs by hash, project settings that affect evaluation}`. It is served only for a request whose signature matches exactly — no resampling, no parameter extrapolation; otherwise `unavailable`. Snapshots preserve an existing approved state during migration (Tunic v10, locked bracers); they never make an asset editable, never count as calibration or held-out evidence and never widen a certified editable domain (§6), and they are **project-private data**: embedded in that project's `.uzp`, never shipped with UzPainter, never copied into another project. A `uzpainter assets snapshot` command records them locally on a machine with the owner's reference licence. The signature's canonical form, the settings it names and the `.uzp` storage are decision 327 (`src/procedural/snapshot_backend.h`, `src/store/snapshots.h`).

Since decision 429, snapshots are also the only route for the reference program's grunges and the three generators that read them: Dirt, Metal Edge Wear and Mask Builder - Legacy. Their output is either a fixed vendor texture or the vendor's seeded sequence (decision 427), which no clean-room kernel reproduces.
- (Until 2026-12-31, when the recording command left the program; stored snapshots are still served.) `assets snapshot` with a `usage` captured on the destination's own mesh and texture set resolution. A grunge is captured as a fill source. A generator is captured in a mask, reading the destination's mesh maps imported into the reference program.
- The signature names the seed, every effective parameter, the resolution, the mesh's identity and, for a generator, each mesh map by hash.
- Any single change is `unavailable`, naming its field.
- The compositor serves grunge snapshots as User fill sources, and the fixed grunges `grunge/rock` and `grunge/dirt-large` as a mask fill effect's source (decision 431). Generator effects and seeded grunge snapshots inside mask stacks are not evaluated: a seeded source differs between reference instances, the capturing session included (`phase3.3_procedural-families` item 2.15).
- Details: `docs/procedural-snapshots.md`.

## 5. What remains unsupported

- Executing arbitrary `.sbsar` files; importing one raises `UnsupportedProcedural{reason: "no runtime"}`.
- Any reference asset outside the certified families until it is reimplemented and calibrated; the capability manifest lists them as release gaps.
- A changed art corpus (replacing a reference asset by a different UzPainter material) is a separately accepted art change, not parity.

These gaps stay visible in the capability manifest; milestones are named by the procedural scope they prove, and no "full replacement" of the reference program's procedural content is claimed while a required gap is open (owner Q5).

## 6. Certification procedure (Tier 2a)

For each asset: three meshes (unit sphere, bevelled cube, hat v6 low with its mesh maps) × resolutions {1024, 2048, 4096} × parameter sets {defaults, each recipe's recorded set, two boundary sets} × seeds {recorded, one other}. Oracles are recorded with the owner's reference program through the documented API and stored privately (`14-…` §6). Compare native outputs; record max/mean/p99 and affected-texel counts; a non-zero residual is a candidate exception for the owner, never a pass.

That matrix is the **calibration set**: the cases a family is fitted against. Fitting them proves the fit, not that edits reproduce the reference program, so certification adds three rules (decision 222):

- **Certified editable domain.** Before calibration each asset declares the domain it will certify, recorded in its provenance record, in `uzpainter assets list --parity` and in the capability manifest:
  - parameters: per parameter a closed range or an enumerated set, inside the documented range found through the `Property` API, plus any joint constraint between parameters;
  - seeds: the seed policy (any 32-bit seed, or a listed set);
  - geometry: the image inputs by checkable properties (mesh-map usages present, their resolution, format and colour space, a single UV tile) and the mesh classes the held-out meshes stand for;
  - output: resolutions, channel formats and colour spaces.
- **Held-out set, reserved before calibration.** In the same recording batch as the calibration set, record an independent held-out set that is never used for fitting: at least one mesh that is not in the calibration set, interior parameter points drawn inside each declared range, seeds that are not in the calibration set, and at least one resolution per family. Its hash list is committed to the batch manifest before calibration starts. An asset is `exact` only if both sets are exact. A held-out case that has been looked at to change a fit is spent: it moves to the calibration set as a regression case, and a new held-out set is recorded before the asset can be certified. A held-out failure is a failure (or a candidate exception for the owner), never a reason to refit on the same cases.
- **Loud refusal outside the domain.** A request whose parameters, seed, image inputs or output settings fall outside the certified domain makes `HlslBackend.canEvaluate` false; unless a snapshot of the project matches its exact signature (§4), it raises `UnsupportedProcedural{asset, reason: "outside certified domain", field, value, certified range}` before any mutation. There is no clamping, no nearest-point substitution and no fallback to a similar asset. The uncovered part of the documented range is listed as a release gap in the capability manifest (`NotYetSupported` in `10-python-api.md` terms).

The certified domain states what the calibration and held-out cases sample; exact results on those cases are evidence for the domain, not a proof over every continuous value in it, and the Tier 2a report says so. Snapshots (§4) stay exact-signature-only migration data and certify no editing.

## 7. Reference API semantics to keep (from `python-doc`)

`SourceSubstance`: `get/set_parameters` (booleans passed as int, as documented; a value that no backend can serve — outside the asset's certified editable domain and matching no snapshot signature of the project — raises `UnsupportedProcedural` before mutation, §6), `get_properties`, `get_preset_list`/`apply_preset`, `image_inputs` with `get/set/reset/remove_source` (bitmap, colour, anchor), `image_outputs`, `output_mapping`, `active_output`, `mask_output`, `resolution: ResolutionOverride{mode, value, log2_offset}` with the documented constraints (power of two in [128, 4096]; `Auto` follows the texture-set resolution; raises for sources used by a Filter effect). Generators bind mesh maps by usage automatically (the vendor's public "Mesh Map" documentation); a missing or invalid mesh map fails evaluation loudly.

The native `ProceduralRef` persists either the legacy `{width,height}` resolution
or `{mode,value:[width,height],log2_offset}`, preserving legacy canonical bytes and
unknown manifest keys. Recipe dumps retain the known fields and strip extras.
`Manual` and `Document` spellings survive native roundtrips. Mixed representations
are rejected. The value pair uses the documented powers of two from 128 through
4096; legacy dimensions retain their existing 128..8192 domain.

`RequestFor` resolves the effective square output before backend admission. `Auto`
uses the parent context (the set in a fill, not necessarily in other uses) and
applies its offset with checked integer exponents. `Custom`/`Manual` uses `value`;
`TextureSet` and `UVTile` require explicit owning-set/current-tile dimensions in
`UseContext`. Only `Auto` uses the offset. Effective sizes outside 128..8192,
rectangles and missing required context are refused without clamping. `Asset`/
`Document` describes vector-file pixel dimensions in the public documentation;
no procedural meaning is inferred. A missing override leaves the existing use
context unchanged. The resolved output enters the snapshot signature, so an
Auto resize cannot silently reuse the previous snapshot. Filter overrides remain
prohibited, including final transaction validation when no filter-content context
was supplied. These native rules do not establish SourceSubstance facade parity.

Scope as implemented (decision 393). `phase3.1_proc-backend-seam` implements and
compares against recordings: `get_parameters`/`set_parameters` (booleans as int,
the reference program's refusal text), `get_properties`, `get_preset_list`, the `image_inputs`
and `image_outputs` lists, `active_output`, `resource_id`, `resolution` with its
`ResolutionOverride` constraints and the Filter restriction, and the observed
Filter source getters. Mesh maps are bound by usage with a loud failure
(`BindMeshMaps`, decision 329). An unservable value refuses before mutation; that
evidence is authored, not recorded. `apply_preset`, the image-input
`get_source`/`set_source`/`reset_source`/`remove_source`, `output_mapping` and
`mask_output` have no recording, because every recorded source has zero presets,
zero image inputs and one output. They stay release gaps, owned by
`phase3.2_source-graph-presets-inputs`; as absent documented symbols they raise
`AttributeError` (decision 107), and nothing here infers their behaviour.
`docs/procedural-snapshots.md` describes the snapshot-backed handles.
