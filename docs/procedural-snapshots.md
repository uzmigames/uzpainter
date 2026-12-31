# Project-private procedural snapshots

> **Since 2026-12-31 UzPainter records no new snapshots.** `assets snapshot`, which drove the reference program, left
> the program by the owner's decision. A project that holds a snapshot opens, evaluates and exports as before, and
> `assets bind-snapshot` still binds one. The parts on recording below say how the stored ones were made.


`UzPainter.exe assets snapshot <project.uzp> --request <request.json>` records a
frozen raster through the owner's locally running, licensed reference program. Start the reference program
with its documented `--enable-remote-scripting` option and close its current project
before running the command. The destination `.uzp` must also be closed in other
UzPainter processes. No external Python installation is required: the command uses
UzPainter's isolated embedded CPython and its shipped recording bridge.

The request has exactly two fields:

```json
{
  "resource": "resource://<shelf>/<resource>?version=<exact-version>",
  "parameters": {}
}
```

Use the exact `Resource.identifier().url()` of a documented `PROCEDURAL` graph
resource. `parameters` supplies finite scalar overrides; an empty object keeps the
source's effective defaults. The recorder reads all resulting parameters back.
Unversioned resources and vectors are outside the recording domain and are refused. No
substitute asset or compatibility alias is selected. This two-field request records a source
with one output and no image input; a source with presets, image inputs or several outputs
uses the multi-output request below.

A colour parameter (`phase3.3_procedural-families` item 2.16) is the seam's tagged colour
`{"type": "color", "working_space": <space>, "components": [r, g, b], "alpha": null}`: the
`GenericColorSpace` name and `value_raw` of the `colormanagement.Color` the reference program reads back
(`set_parameters` takes only a `Color`). The space the reference program reports depends on the source's
context: the capture's split sources read Raw, a material source sRGB, with the same
components. The capture records the split readback, as for every parameter, and matches a
requested colour and the material source's colour by their components. A requested colour is
in sRGB or Raw: a Working colour reads back with another value (the 2026-11-11 material channel
survey). Scalar signatures and metadata keep their bytes.

## Multi-output captures

A request with exactly four fields records every output of one graph source state, a
material included (decision 412 §3, decision 413):

```json
{
  "resource": "resource://<shelf>/<resource>?version=<exact-version>",
  "parameters": {},
  "preset": "<preset name>" | null,
  "inputs": {"<image input>": {"color": [r, g, b]} | {"bitmap": "<absolute path>"} | {"remove": true}}
}
```

The recorder sets the parameters, then applies the preset with the reference program's own
`apply_preset` (a preset excludes parameter overrides), then plugs each named image input:
a working-space `Color`, a bitmap imported as a project texture (its file is staged in the
private work directory), or the reference program's own `remove_source`. Inputs the request does not name
stay unplugged and must read back as unplugged. Each output the source lists is then
selected in turn and exported twice through both paired channels, User0 L32F and User1
RGB32F. Every output gives two snapshots, one per channel view (1 and 3 channels), each the
exact float32 export of that channel; neither view is derived from the other, and each
repeat must equal its first export at the float32 bit level.

The signature's `preset` is the requested preset, and its `inputs` hold each plugged input
as the reference program reads it back: `{"bitmap_sha256": <SHA-256 of the file>, "colour_space": <read
back>}` or `{"working_colour": [r, g, b]}`, compared by value. A requested colour must read
back unchanged and a bitmap must read back as the staged file's import. An unplugged input
is absent. The reference program's `remove_source` reads back as a uniform colour, so its state and a
uniform colour of the same working value have one signature; a project keeps the first one
recorded.

The receipt (`uzpainter/procedural-capture/2`) also records, for the same state: each
preset applied by the reference program with the resulting parameters, after which the captured
parameters are set back and the whole readback must equal the captured one; and both
output contexts, namely what the split sources' `output_mapping` and `mask_output` give,
and a material fill of the same resource and state inserted, read (`output_mapping`,
`mask_output`, its active channels, what `active_output` raises) and deleted again. The
material source must read the same parameters and input sources. Each snapshot stores
these observations as schema `/4` metadata (below). The command commits one transaction
per snapshot, saves, reopens, checks every stored raster and its observations, and prints
the asset pin and the list of signature hashes.

## Captures on the destination's own mesh (decision 429)

The reference program's grunges and the Dirt, Metal Edge Wear and Mask Builder - Legacy generators that read
them are served **only** from these project-private snapshots (decision 429, the owner's
"snapshot-only" route of 2026-11-10). UzPainter's own kernels for them (decisions 329, 331) are not
exact and never serve them; their `@1` records stay `unavailable`, with no alias. Without a
snapshot of the exact signature the source is refused as `unavailable`, naming the first
differing signature field; nothing is substituted, resampled or interpolated. For a
`uzasset://snapshot/` pin, the seam and admission return the snapshot backend's refusal
(`UnsupportedProcedural{reason: "no snapshot with this signature", field: ...}`). A snapshot is never
stored in the repository, never shipped and never transported by a recipe.

A multi-output request with a fifth field `"usage": "MATERIAL"` (item 2.16) is the same
capture on the destination's own mesh and texture set resolution, in the destination domain
below: the reference program creates its disposable project from the destination's mesh at its resolution, and
each stored signature (resolution, settings and mesh identity, seed, preset, plugged inputs and
view) must be exactly what the destination's own texture set asks for (`SnapshotSetRequest`).
The receipt is `uzpainter/procedural-capture/2` with `usage` `MATERIAL`.

A request with exactly three fields captures on the destination's own mesh and texture set
resolution:

```json
{"resource": "resource://<shelf>/<resource>?version=<exact-version>", "parameters": {}, "usage": "PROCEDURAL" | "GENERATOR"}
```

Set the seed as the `$randomseed` parameter; an empty object keeps the source's defaults, its
default seed included. The destination must hold exactly one texture set of one UV tile 1001,
square, at a power-of-two resolution from 128 to 4096, on an imported self-contained OBJ mesh,
with the project settings of the supported capture domain below. The reference program creates its disposable
project from that mesh at that resolution and must name its one texture set as the destination
does.

- **`PROCEDURAL`** (a grunge): the resource must carry the reference program's `PROCEDURAL` usage. It is captured
  as the paired User0 L32F and User1 RGB32F fill source of the two-field capture, with the same
  readbacks and `source_metadata`.
- **`GENERATOR`**: the resource must carry the reference program's `GENERATOR` usage. Every mesh map bound to the
  destination's texture set is written from its stored bytes, imported into the reference program as a project
  texture and bound to the same usage with the documented `set_mesh_map_resource`; every other
  usage must read back unbound. The generator is the only effect in the black mask of a white Raw
  fill above a black Raw base fill, both Normal at opacity 1 on User0 L32F and User1 RGB32F, so each
  channel holds 0 (1 - m) + 1 m of the generator's value m (the layout of the generator goldens of
  decision 423). The generator must list one output. No `source_metadata` is recorded: the readback
  is the mask's source, not a paired fill source.

Both exports of both channels must be equal at the float32 bit level, as in the two-field capture.
The receipt is `uzpainter/procedural-capture/3`. Its signature holds:

- the effective parameters, the seed and the output id;
- the resolution, which is the destination texture set's;
- the destination's settings, including the mesh SHA-256 and import report hash;
- for a generator, every bound mesh map as an image input by usage, with its SHA-256 and spec;
- `mesh.class` `quad`, a constant of this route (the mesh's identity is the settings' hash).

Before the transaction, the command rebuilds the request the destination's own texture set asks
for with those parameters. It uses `SnapshotSetRequest`, or `SnapshotGeneratorRequest` for a
generator, whose inputs are `SnapshotMeshMapInputs`. That request must have exactly the receipt's
signature. A different seed, parameter, resolution, mesh or mesh map therefore gives another
signature and is refused.

Serving: a grunge snapshot binds to a User L32F fill (`assets bind-snapshot`) and is evaluated by
the fill provider at its texture set's resolution, on any mesh and resolution of the domain above.
A generator snapshot is served by `SnapshotBackend` for `SnapshotGeneratorRequest`.

Inside a mask stack (decision 431): a fill effect of a mask may read a snapshot of the fixed grunges
`grunge/rock` and `grunge/dirt-large` as its source. The source names its output with `mask_output`
(a mask-stack procedural maps no channel), and takes no preset, image input or plugged source.
The reference program reads it as its 16-bit code, so the provider serves the UNORM16 code of each stored value,
and the mask arithmetic is the evaluator's (`parity/semantics/masks-levels.json`). Seeded grunge
snapshots and generator effects stay refused in a mask: each reference instance of a seeded source can
differ from another one on a few texels, in the capturing session too, so the capture does not
predict the mask stack (`docs/analysis/proc-grunge-families/05-snapshot-in-mask-session-2026-11-11.md`).
They stay release gaps (`phase3.3_procedural-families` item 2.15).

Evidence over a real private capture: `tests/procedural/test_proc_grunge_snapshot_served.py`, from
the capture `tests/python/capture_grunge_snapshots.py` (owner's machine, under the reference lock).
It checks the fixed `rock` and `dirt-large`, `dirt-a` at seeds 1 and 2, and Dirt (default seed and
seed 2), Metal Edge Wear and Mask Builder - Legacy on the authored plane at 256 px with four
authored mesh maps:

- every snapshot is `Stored` and `Evaluate`d byte-equal to its reference program export;
- the project's own request gives each stored signature;
- a changed seed, parameter, resolution, mesh or mesh map is `unavailable`, naming its field;
- each grunge binds to a fill and is served after reopen.

Acceptance evidence over a real capture: `tests/procedural/test_proc_snapshot_served_capture.py`
opens a copy of the private decision-413 capture project (20 snapshots), loads it through
`SnapshotBackend::Load` (`uzp-procedural-tests snapshot-served`) and requires `Stored` and
`Evaluate` of every entry to equal, byte for byte, the float32 samples of the reference EXR export
its receipt pairs with that signature, decoded independently in Python (both exports of each
capture equal). It skips as `oracle_unavailable` without the store record and the five receipts.

## Supported capture domain

The destination must contain the exact authored mesh installed at
`assets/snapshot/plane.obj`, including its original byte identity. Project settings
must use the default workflow, Legacy colour management (the native empty mode
also denotes Legacy), OpenGL normals, PerVertex tangents and mesh scale 1, with no
colour configuration, working-space override or I/O rules. The reference program must use its
documented Legacy environment selection: neither `OCIO` nor `PAINTER_ACE_CONFIG`.

The recorder creates its own disposable project with a 128 by 128 texture set. It
removes that new project's initial layers and creates one visible fill layer with
User0 L32F and User1 RGB32F. Both sources have identical effective parameters and
the same singleton output, no image inputs, Auto resolution with zero offset,
identity UV projection, nearest filtering, no wrapping, Normal blending and opacity
1. Auto resolution follows the fill's texture set, as documented by A-PYDOC.

Before and after exporting, readbacks verify the full root-layer list, absence of
content effects and masks, layer visibility, channel formats, projection, source
state, texture-set resolution and absence of UV-tile workflow. Each mutating or
capture operation checks the owning reference process and unique imported mesh path.
A different open project is never closed. Shelf crawling must finish before the
exact resource lookup; project readiness alone does not imply resource readiness.

Two exports of each channel use EXR float32 with passthrough padding and no
dithering. Every scalar texel must match each RGB component and its repeat at the
float32 bit level. No conversion, resampling, tolerance or extrapolation is applied.
These controls establish this narrowly defined full-coverage capture recipe. They
do not certify a procedural implementation or generalize to arbitrary meshes,
projections, material outputs or parameter families.

## Storage and result

The destination stays locked during recording. UUID, revision, evaluation settings
and the actual mesh resource hash come from that document. A hash of the import
report, excluding source-file metadata, also pins external glTF buffers and mesh
derivation settings. Older signatures lacking that hash do not match projects
with an effective import report and require a new capture; their stored rasters
remain intact. The native command
checks returned identity, signatures and file hashes, decodes the exports at their
native precision, and writes one store transaction. It then saves, closes, reopens
and checks `SnapshotBackend.Stored` against the decoded capture before reporting
success. Preflight and capture refusals do not submit a transaction.

The private asset pin is `uzasset://snapshot/<sha256>@1`, where the digest names the
complete observed, versioned ResourceID. This is a snapshot identity, not an asset
library alias or a certification. The full signature, including effective defaults,
is available in the receipt. A different signature is unavailable; capturing a
snapshot does not make its parameters editable.

The command prints one `UZP_JSON:` result with the asset pin, signature hash,
committed revision, `verified_after_reopen` and receipt path. Errors return exit
code 3; malformed command-line usage returns 2. Private requests, readbacks, exported
pixels, recorder hashes and receipts remain under
`%LOCALAPPDATA%/UzPainter/snapshot-recordings/`. They are never installed as assets
or committed to the repository. The raster itself is embedded in its destination
`.uzp`; copying a reference into another project does not copy the snapshot.

Run `UzPainter.exe inspect <project.uzp> --verify` to inspect the stored entry and
project integrity. The recording command requires no local GPU evaluation by
UzPainter; the reference program alone computes the captured source.

## Explicit fill evaluation and export

An explicit native `ProceduralRef` can bind the recorded asset pin, every effective
parameter and a singleton output mapping to a User channel. The current evaluator
admits only User L32F on one square texture set of tile 1001 at 128 to 4096 px, with the
recorded Legacy settings and identity UV projection. The source resolution is the set's (the
two-field capture records the authored plane at 128 px); the mesh's identity is a signature
field, so a snapshot serves only the mesh it was captured on (decision 429). It never selects a snapshot
implicitly, guesses an output, resizes its raster or invokes a procedural family.
Both Python packages expose these stored fill sources through `get_source()` as
`SourceSubstance` handles, resolved again on every call.

The signature seed comes from the effective `$randomseed` integer parameter;
absence means zero. Signed int64 values retain the same uint64 bit representation
used by snapshot ingestion. A different seed changes the signature, and floating
or boolean seed values are refused before mutation or evaluation.

The provider loads the authoritative project-private plane and uploads its float32
bits directly. Signature, raster digest and plane provenance participate in DAG
hashes. Memory and persistent cache reads recheck the authoritative plane;
missing, corrupt or foreign data cannot be served by a previously cached result.
Mutations reject unsupported final states atomically. Native transactions may
temporarily resize or rebind a source, provided their final state is supported.
An unrelated edit remains possible when the project already contains an
unsupported reference.

Source serving preserves the stored float32 bits after original-project reopen and
bundle import. Final channel output still follows the compositor's recorded readout
arithmetic; EXR32f passthrough encoding preserves that final output. For this User
channel, full-coverage readout is `float32(1 + float32(v - 1))`, which can change low
bits of an arbitrary authored source raster. Export receipts list `procedural_snapshots`
with signature, project UUID, plane/version ids, chunk root and raster SHA-256; a plane is not
misreported as an imported resource hash. Recipe rebuild explicitly refuses these
project-private dependencies because recipes do not transport their planes. Reopen
the original project or import its bundle instead.

CPU integration evidence: `tests/python/test_snapshot_source_export.py` drives
`tests/export/snapshot_source_test.cpp`, compares every exported float32 bit and
checks receipt schema, transaction rollback, persistent hits, corrupted retained
inputs and a foreign store UUID. This synthetic transport test establishes no new
reference parity or certified editable procedural domain.

## Binding a stored snapshot

`UzPainter.exe assets bind-snapshot <project.uzp> --request <bind.json>` binds one
snapshot already stored in the project as the source of a fill layer channel. The
request is closed: exactly `signature_sha256`, `node`, `channel` and
`resolution_override`. `resolution_override` is required. `null` means the bound
reference deliberately has none. Otherwise it is exactly `{mode, value, log2_offset}`.
Nothing is defaulted, and no Auto, Manual or nominal value is inferred from the effective
raster size.

Before any transaction, the command:

- looks up the exact signature hash in the project's snapshots, refusing a malformed
  or foreign entry, a signature with a preset or image inputs, and anything but one
  named raw F32 scalar output;
- requires the node to be an existing fill layer outside every mask, in split source
  mode, whose channel is an active User channel of its stack in L32F (fill effects are
  not bound);
- builds the reference from the complete selected signature (asset pin, every effective
  parameter, output) with an explicit channel mapping and the supplied override;
- rebuilds the use context from the target's own texture set, evaluation settings,
  dimensions and `$randomseed` (`SnapshotUseContext`, shared with the evaluator's
  provider). The context's signature must be exactly the selected hash. An override
  whose effective size differs from the snapshot's is refused, and nothing is resized.

The provider must then serve that signature for the candidate state. Recorded metadata
is not required: `/1` entries and entries without metadata bind as well. The bind is one
`SetFillProcedural` transaction (the body `SetGrungeSource` delegates to) through the
project store, with the snapshot backend and
the support check on the final state. Its operation key includes the base revision and
the complete override, so binding A again after A, B does not replay the first operation
and leave B bound. When the channel already holds exactly the same complete reference,
including the override or its explicit absence, the command reports `unchanged` and
writes nothing. After saving, it reopens the project and verifies the complete reference,
the signature, the served raster and, when recorded, the metadata. A refusal (exit 3,
`status: refused`) changes nothing.

CPU evidence: `tests/python/test_bind_snapshot_cli.py` drives the installed command over
two authored synthetic snapshots (`uzp-export-tests snapshot-bind`). It covers getters
after reopen, 0 to 1 to 0, a nominal Auto override kept as given, no-op repeats, and
refusals that leave the file bytes unchanged. This route establishes no reference parity.

## Editing a stored source

`get_parameters()` returns a copy of the stored scalar parameters. `set_parameters()`
merges the supplied keys, preserving omitted values and exact integer precision.
Unknown keys, booleans, non-finite numbers, structured values and scalar type changes
are refused. An effective change succeeds only when the destination project already
holds a snapshot with the resulting complete signature. This selects recorded data;
it does not interpolate values or execute the procedural asset.

`active_output` reads and edits the explicit singleton output mapping. `resource_id`
identifies the stored UzPainter pin as `resource://uzasset/<family>/<id>?version=<version>`;
it does not reconstruct the original vendor identifier from its hash. When the snapshot of the
source's current exact signature recorded an observed ResourceID (schema `/3`, below), it
returns that observation instead. The native API exposes this as a method, and the reference
facade as a property.

Explicit `resolution` overrides read and write mode, value and offset through the
existing resolution admission rules. The native API uses `_ResolutionOverride` and
returns `None` for an absent override; the facade uses the public `ResolutionOverride`
dataclass and refuses that absent case because the snapshot contains no recorded
asset-default resolution metadata. Legacy fixed dimensions read as Manual with offset
zero. Dimensions outside the public 128..4096 value domain are refused without clamping.

Every setter validates before durable mutation, invalidates the affected texture and
participates in native transactions. Unsupported final states roll back, while temporary
unsupported values may be restored before commit. Source replacement or deletion makes
existing handles fail. Reading recorded presets, properties, image inputs and outputs,
typed parameters and the observed ResourceID is covered under "Recorded source metadata"
below. Stored asset defaults still require their own metadata. Preset application,
image-input editing and multi-output material binding are described under "Material sources".

## Recorded source metadata

A snapshot entry may carry an optional `source_metadata` member beside its signature:
`{"schema": "uzpainter/procedural-source-metadata/1", "asset": "<asset>@<version>",
"image_outputs": [...]}`. `asset` is the signature's exact pin. `image_outputs` is the
source's complete ordered list of output identifiers (A-PYDOC `SourceSubstance.image_outputs`),
which must include the signature's output id, with no repeats or empty names. The metadata is
not part of the signature, so `SignatureJson`, `SignatureHash` and `RequestFromSignature` are
unchanged. An absent member means "not recorded" and is never written as empty or null.
Entries recorded without it, and their transactions' idempotency keys and arguments, keep
their bytes. A malformed member, a pin of another asset or version, a repeated name or a list
without the signature's output makes the entry malformed. That is refused at commit and
before staging, without mutation. A snapshot stays immutable, so other metadata for an already
recorded signature is refused rather than merged.

`UzPainter.exe assets snapshot` takes the metadata only from the capture receipt's paired
readback. Both sources must name the requested resource, report the signature's output as
`active_output`, and list exactly that output, because the capture domain is a singleton output
source. Anything else is refused before the transaction. When metadata is recorded, its
canonical SHA-256 joins the operation's arguments and idempotency key, so a recording with other
metadata never replays an earlier receipt. The command verifies the stored list after reopen.
The member travels with save, reopen and bundle import. Like the snapshot itself, it is
project-private and stays out of recipes and public fixtures.

Schema `/2` adds optional observations from the same paired readback: `image_inputs`, the
`presets` of `get_preset_list()` and `properties`. Each property is one `get_properties()` entry,
described by exactly its documented getters (`value`, `name`, `short_name`, `label`,
`widget_type`, `enum_values`, `properties`). Its `name` must equal its key, and its `widget_type`
must be one of the documented widget types. An absent member means "not observed"; an empty one
is an observation and reads back as `[]`. Metadata with only `image_outputs` is still written as
`/1`, so 2.6d's entries and idempotency keys keep their bytes. `/1` entries stay readable, and a
`/2` member under `/1` is refused.
`SourceSubstance.image_inputs`, `get_preset_list()` and `get_properties()` return copies of these
observations for the current exact signature. `get_properties()` returns `properties.Property`
handles over the recorded descriptors, the same class as baking's. Unobserved members raise
`UnsupportedProcedural`.

`SourceSubstance.image_outputs` (both APIs) resolves the source again and returns a copy of the
list recorded with the snapshot that serves the source's current exact signature. Another
signature's snapshot is never consulted, and nothing is inferred from the output mapping. A
snapshot recorded without metadata, and a generator or filter effect source, raise
`UnsupportedProcedural`. A stale handle keeps its `ValueError`. Native evidence:
`uzp-procedural-tests snapshot-metadata` (`tests/procedural/test_proc_snapshot_recording.py`);
API evidence: `tests/python/test_pyapi_substance_sources.py`, whose alternate synthetic
snapshot records `["scalar", "aux"]`. Exports are unchanged.

Schema `/3` (decision 361) adds two observations, each optional on its own:

- `typed_effective_parameters`: the complete raw map `get_parameters()` returned, JSON types
  kept, so an integral float stays a double (`2.0`, where the signature, which encodes numbers by
  value, writes `2`). Values are int64, finite double or string only. Its keys must be exactly
  the signature's parameters, and each value must equal the signature's by value
  (`store::ParamByValue`, the store's mirror of `ParamJson` for scalars). Nothing is converted,
  and no parameter is ever inferred from `properties`.
- `observed_resource_id`: `{url, context, name, version}`, exactly as the documented ResourceID
  getters returned them, every part nonempty. The URL must be the requested resource of the
  capture and the resource whose SHA-256 the snapshot pin names (`uzasset://snapshot/<sha256(url)>@1`).

Schema `/5` (item 2.16) is `/4` for metadata holding a colour: a typed parameter, a preset
parameter or a property value may then be a tagged colour, compared by value (each component as
the signature encodes numbers), and `contexts.material` also holds `colour_spaces`, the space the
material source reads each colour parameter in. `/5` is written only when a colour is present; a
colour under `/1` to `/4`, and `/5` without one, are refused.

Schema `/4` (decision 413) adds the multi-output observations, each optional on its own:
`preset_parameters` (per preset, the raw parameter map the reference program's `apply_preset` gave from the
recorded state, keyed exactly by the observed presets and the signature's parameters),
`input_sources` (each image input's source as read back: what `get_source` raised, a
`SourceUniformColor` working value, a plugged `SourceBitmap` by file SHA-256 and colour space,
or, for an unplugged input, the `SourceBitmap` the reference program returns, whose `resource_id` raises;
consistent with the signature's plugged inputs) and `contexts` (the split and material
outcomes above, the material mapping from channel types to listed outputs). `/4` is written
only when one of them is present.

`/3` is written only when one of them is present, so `/1` and `/2` entries keep their bytes. A
`/3` without either member, and either member under `/1` or `/2`, are refused. The receipt reader
takes the typed map from the paired sources' raw parameters, which must be canonically identical.
It refuses a capture with a parameter outside the typed domain rather than drop its type. The
observed ResourceID is read only when the bridge reported `source.resource_id`. An existing entry
is never enriched: a new observation needs a new capture of a new fixture.

`assets bind-snapshot` binds the typed map when it is recorded, and otherwise the signature's
parameters. `SignatureJson` and `SignatureHash` are unchanged, because they encode by value.
`SourceSubstance.resource_id` returns the observed ResourceID for the exact current admitted
snapshot when it was recorded: native `uzpainter_native.resource._ObservedResourceID`, facade
`resource.ObservedResourceID`. Both are provenance only. They return the recorded parts, and
`url()` returns the recorded URL, never one rebuilt from the parts. They are not resource IDs any
call resolves, imports, binds, searches or replaces with. The native calls refuse them by type
and the facade's `to_native` raises `ValueError`, before any change. The internal pin is returned
only when the observation is legitimately absent: no snapshot holds the exact signature, or it
recorded no observed ResourceID. A corrupt, foreign or unloadable store, or a use outside the
admitted domain, raises `UnsupportedProcedural`. Effect and mono mask sources keep their pin.
Evidence: `uzp-procedural-tests snapshot-metadata` (`/3` codec, receipt, refusals, immutability,
save and reopen), and `tests/python/test_bind_snapshot_cli.py` (typed bind, observed and pinned
identities, provenance-only refusals).

Reference evidence is limited to fill sources: the strict replay of three admitted api probes over
an own-reference `/3` capture (`tests/python/test_snapshot_capture_replay_v3.py`, private derived
project resolved by hash). It covers `source-substance-single-output` (53 steps),
`source-substance-booleans-filter` fill steps (9) and `source-substance-held-property` (7). Each
is compared in both recordings, the second after a real save, close and reopen: 138 operations,
all exact, types and `resource_id` included. The booleans probe's filter steps 19-24 have their
own replay (`tests/python/test_pyapi_effect_sources.py`). Its filter steps 16-18 have no compared
replay, because effect sources hold no recorded observations. No other capture domain, family or
parity is established. The legacy `/2` capture's replay
(`tests/python/test_snapshot_capture_replay.py`) keeps its two reported differences (internal pin,
integral float read as an integer).

## Material sources (decision 416)

`FillLayerNode.set_material_source(ResourceID)` binds the project's own multi-output capture
(above) of that resource. The capture is found by its observed URL (schema `/3`). It must hold
exactly one recorded default parameter set with no preset and no plugged input, and its `/4`
material context. Otherwise the call raises `NotYetSupported` before any change. The fill
switches to `SourceMode.Material`. Its active channels are the recorded ones, which for the
decision-412 starter material is Height only. Its reference holds the recorded output mapping,
no mask output (the reference program's default) and no resolution override.

The reference program writes a material's output into every active channel (decision 432). The evaluator
composes each active channel from the snapshot of the output that `output_mapping` gives it, in
that channel's view, by the rules below. The support check admits only Height for now: every other
active channel is refused before any change, naming `phase3.3_procedural-families item 2.16`,
until a golden recorded in the capturing reference session is admitted (decision 431). `x` is the
L32F view and `(r, g, b)` the RGB32F view of that output; `tz16` is binary16 rounding toward zero.

- **Height** (L16F or L32F): `tz16(float32(2 x - 1))`, the Height channel's own rule for float
  operands, applied through the fill's Height blending (P413-A). A mask output equal to Height's
  output leaves Height unchanged. Any other mask output is refused by the support check before
  any change, naming `phase3.3_procedural-families item 2.7`. Its r1 is fitted, but the reference program's
  value after save and reopen is one binary16 ulp lower (P413-C).
- **BaseMetalness, SpecularRoughness** (L8): `((k >> 4) 255 + 2047) >> 12` of the 16-bit code
  `k = round(65535 x)`, the survey's rule, on views within 1/64 of a code only (felt's views are
  exactly `k / 65535`, leather grain's within 0.003 of a code). For `x` exactly the float32 of
  `k / 65535` it is the tile store's L8 write rule.
- **BaseColor** (sRGB8): the code `round(255 v)` of each component `v` of the RGB view, with no
  transfer, on binary16 views in [0, 1] only.
- **Normal** (RGB16F): `(tz16 r, tz16(1 - g), tz16 b)`. Over the empty stack the reference program's default
  NormalMapDetail of a material fill writes this value itself, so the evaluator composes it as
  Normal there.

The four non-Height rules match the 2026-11-11 survey's default felt and leather grain fills, and
a capture of those materials in another reference session, on every texel
(`docs/analysis/proc-material-families/03-material-channels-2026-11-11.md`). They are measured
only for the fill alone over the empty stack: a visible root layer that is the only layer
contributing to the channel, with no mask, geometry mask or content effect, at opacity 1 in
the reference program's default mode (Normal; NormalMapDetail on Normal), with the reference program's default mask output.
The support check refuses any other configuration, an unmapped channel and any other channel or
format, naming item 2.16, on every edit of the stack. Authored evidence on both lanes:
`tests/procedural/test_material_channel_rules.py`.

The material's `SourceSubstance` covers these members:

- **Colour parameters.** The native `get_parameters` returns a colour parameter as the seam's
  tagged colour, in the capture's space (Raw); the material context records the space the material
  source reads it in (`/5` `colour_spaces`, sRGB). The facade returns it as a `Color` of those
  components in that space and takes only a `Color` in `set_parameters` (a list or tuple raises
  the reference program's `TypeError`). No recording observed a colour edit's readback on a snapshot source, so
  a colour edit is refused before any change.
- **Snapshot reads.** `get_parameters`, `get_properties`, `get_preset_list`, `image_inputs`,
  `image_outputs` and `resource_id` read the snapshot of Height's output at the current exact
  signature.
- **`active_output`.** Reading or setting it raises the reference program's `EditionContextException` ("Only
  valid in single channel context").
- **`apply_preset(name)`.** It sets the preset and the parameters that the reference program's own
  `apply_preset` gave for that preset (`/4` `preset_parameters`). A name that is not recorded
  raises the reference program's `ValueError`.
- **Image inputs.** `get_source(name)` returns the input's source. A plugged working colour is a
  `SourceUniformColor`. A plugged bitmap is a `SourceBitmap` that reads back as `Data`. An
  unplugged input is the `SourceBitmap` the reference program returns, whose `resource_id` raises the recorded
  `ValueError`. `set_source` takes a working-space `Color` or an imported bitmap's `ResourceID`.
  `reset_source` unplugs the input, and `remove_source` plugs a working black colour. Plugged
  inputs are stored as `ProceduralRef.input_sources`, which is written only when non-empty, and
  they enter the signature.
- **`output_mapping`.** It is an `OutputMapping`. Iteration gives the mapped channel types and
  subscription gives the output. An unmapped channel raises `ValueError("output not found")`.
  Assigning an item to a listed output edits the source.
- **`mask_output`.** It reads the stored output or the recorded default. Assigning the default
  back raises `ValueError("Invalid output name ...")`.

On a split source, the `output_mapping` property returns an `OutputMapping` whose iteration,
`len` and subscription raise `EditionContextException` ("Only valid in multi channel context").
`mask_output` raises the same.

Every edit that no recording observed refuses before any change. This covers:

- `set_parameters` and the `resolution` setter on a material;
- a whole mapping assigned at once, an unlisted output or input name, a mask on a split source;
- a non-working colour, or an anchor reference (`phase4.1_nodes-instances-anchors`).

The material's `resolution` getter raises `UnsupportedProcedural`, because the capture records no
default resolution. Split sources of a graph resource on a template or User RGB channel stay
unbound. They are refused by the support check and `assets bind-snapshot`, and their stores are
not derivable from the captured float views (P413-D).

Evidence: `tests/python/test_material_source_replay.py` replays these goldens over the private
decision-413 capture project and compares them exactly with the decision-112 trace:

- `source-substance-channels-material-only` and the eight unmasked P413-A state goldens;
- `source-substance-masked-by-height` and `-masked-by-normal-swap` (r1, r2 and r3);
- `source-substance-presets-inputs` r1 up to s88;
- the material steps of `source-substance-mapping-access`.

The outputs it does not compare are listed in the test with their reasons. Authored native
coverage is `tests/procedural/test_material_snapshot_source.py` (`uzp-export-tests
snapshot-material`).

## Generator and filter effect sources

A stored generator or filter effect returns its procedural from `get_source()` as a fresh
`SourceSubstance`, or `None` when the effect has none, as documented. The handle reads
the effect's parameters, its pinned UzPainter identity and its explicit resolution
override through the same accessors as a fill source. On a filter source, `active_output`
raises `EditionContextException` ("Only valid in single channel context"), as the reference program does.
On a generator source, whose reference behaviour is unrecorded, it stays refused.

Reading or setting the resolution of a filter's source raises `ValueError` ("Resolution
property is not available on a FilterEffectNode.") before any other check. This is what
the reference program does in `tier0/api-probes/source-substance-booleans-filter`, r1 and r2; A-PYDOC
documents only the setter. The stored document already rejects a filter resolution override. No backend evaluates generator or filter effects yet. Every
other edit therefore fails the transaction's final-state support check with
`NotYetSupported`, naming `phase3.2_proc-generator-families` or
`phase3.2_proc-filter-families`. The revision is unchanged, and nothing is clamped or
substituted. When those owners evaluate these effects, generators bind their mesh maps
by usage from the owning texture set through the native `BindMeshMaps`, which fails loudly
on a missing or invalid map. Inserting these effects and `set_source`/`remove_source` stay
release gaps (`phase3.3_procedural-families`).

`tests/python/test_pyapi_effect_sources.py` stores one fill with a generator, a filter and an
empty generator through `uzp-export-tests procedural-effects`. It checks both APIs for reads,
None, refusals before mutation and save/reopen. Its pins are synthetic test references.

`tests/python/test_pyapi_substance_sources.py` exercises both APIs with two authored
snapshots whose float32 rasters differ. It verifies exact exports after edits, save/reopen,
reversion and failed transactions against an independent float32 readout calculation,
and verifies the alternate source's stored bytes separately. The `SourceSubstance` symbols the
strict replay exercises are `supported` (decision 112, `facade/snapshot-v3/*` in
`tools/capabilities/tier0-trace.json`): the class and its `active_output`, `get_parameters`,
`get_preset_list`, `get_properties`, `image_inputs`, `image_outputs`, `resolution`,
`resource_id` and `set_parameters`, with `Property.properties` for recorded sources. Every
other source entry keeps its own status: effect-source reads stay `pending-evidence`, and
insertion, `set_source`/`remove_source`, presets and arbitrary `.sbsar` stay release gaps.
The current compared evidence is the strict replay of the own-reference `/3` capture described
under "Recorded source metadata": 138 fill-source operations of three admitted probes, all exact
in both recordings, including `resolution.value` (a list) and `resource_id`. That
`resource_id` is the observed reference ResourceID, which is provenance only: binding,
resolving, importing or searching by it is deliberately unavailable, and the source stays
bound to its UzPainter snapshot pin. Skipped getters or substituted identities never count
as matching evidence.
