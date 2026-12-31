## 1. Prerequisites
- [x] 1.1 Prerequisites accepted: phase0.6_procedural-feasibility, phase2.10_pilot-tunic-recovery — met (2026-11-08): both are archived (`.rulebook/archive/2026-10-10-phase0.6_procedural-feasibility`, `.rulebook/archive/2026-11-05-phase2.10_pilot-tunic-recovery`), so decision 393 point 5's prerequisite split is no longer needed.

## 2. Implementation
- [x] 2.1 Define `ProceduralRequest`, `IProceduralBackend` and `ParityStatus`; implement backend order Snapshot → Hlsl and `UnsupportedProcedural{asset, reason}` raised before any mutation; `HlslBackend.canEvaluate` checks the asset's certified editable domain (parameter ranges and joint constraints, seed policy, geometry inputs, resolutions, formats and colour spaces; `05-procedural-content.md` §6, decision 222) and refuses outside it with `reason: "outside certified domain"`, the field, the value and the certified range
  - Note (2026-10-19): `src/procedural/seam.{h,cpp}`. `ProceduralRequest`, `IProceduralBackend` (`Status`, `CanEvaluate`, `Refusal`, `Evaluate`), `ParityStatus` (exact, calibrated with per-unit residuals, unavailable), `ProceduralSeam` (snapshot, then hlsl) and `UnsupportedProcedural{asset, reason, field, value, certified}`, returned before any backend plans or evaluates. `CheckDomain` mirrors `proc_cert` `Domain.refusal` (decision 303): parameters, exact joint constraints, preset, seed policy, mesh class, UV tiles, image inputs and output by resolution, format, colour space and channels, and the tile. The seam selects the HLSL backend only for a family whose status is `exact`. Evidence: `uzp-procedural-tests seam` and `domain`. Wiring the seam into document edits (the revision check of 3.1) is not done here.
- [x] 2.2 Implement the `HlslBackend` host: family registration, generated HLSL compiled through the render core with `precise` arithmetic, content-hash kernel cache
  - Note (2026-10-19): `src/procedural/hlsl_backend.{h,cpp}`. Families register per pinned asset (a second registration and a non-float32 output domain are refused). Each pass is a generated HLSL body over a fixed wrapper, compiled through the engine's `KernelCache` (DXIL or SPIR-V, `-Gis`, content-hash key). Parameters travel in a structured buffer and the seed in a root constant, so edits reuse the kernel. Passes chain on the GPU, then the last pass is read back. A CPU reference lane and a diagnostic candidate lane exist; the seam never selects the candidate lane. Missing or invalid image inputs fail loudly. Evidence: `kernels` (10 kernels, both targets, NoContraction in SPIR-V, cache hits) and `gpu` (DX12). The host writes float32 only; quantised outputs belong to the families that are fitted to them.
- [x] 2.3 Implement the shared primitive library (Perlin 1985/2002, simplex, Worley, fBm, morphological and blur operators) with a provenance note per primitive
  - Note (2026-10-19): `src/procedural/primitives.{h,cpp}` (CPU reference) and `shaders/proc_primitives.hlsli` (mirror). The library has an integer-computed correctly rounded square root, pcg3d hashing, Perlin 1985 and 2002, 3D simplex (Gustavson), Worley F1/F2 (three metrics), fBm, dilation and erosion (square or disk), and the separable box and Gaussian blur. Subnormal results are flushed explicitly on both sides, and nothing uses division, hardware sqrt or transcendentals. Provenance per primitive: `src/procedural/primitives.provenance.json`, public papers, books and standards only.
- [x] 2.4 Implement the asset library: `uzasset://<family>/<id>@<version>` pinned in the project, per-family provenance records, internal alias table for `resource.search`
  - Note (2026-10-20, decision 324): `src/procedural/asset_library.{h,cpp}` and the shipped library `assets/procedural/` (installed as `bin/assets/procedural/`). It holds one provenance record per pinned asset, with the harness's domain JSON, and an alias table. The load refuses the whole library when any clean-room or alias rule breaks: Apache-2.0 only; public sources only (paper, book, standard, approved `A-` source); UzPainter names; no extra member; and aliases only to `exact` assets of the same usage. Pins resolve at their exact version or raise `UnsupportedProcedural` naming the versions held. `PinnedAssets`/`CheckPins` read a project's pins. The facade's `resource.search` answers only from the library: `s:uzpainter` lists it, a reference program name resolves only through the alias table, an unaliased name raises `UnsupportedProcedural{reason: "no certified family"}`, and every other query form is `NotYetSupported`. The shipped library holds no asset (no family is certified), so `resource.search` stays a release gap in the inventory. Evidence: `uzp-procedural-tests library` (28 checks) and `library-load` (14 refusals), `tests/procedural/test_proc_asset_library.py`; `tests/python/test_pyapi_asset_library.py` (search on the shipped and the fixture library); `test_capability_conformance.py` (release gap refused, public names listed). The fixture families are synthetic test probes.
- [x] 2.5 Implement `uzpainter assets list --parity` and `.sbsar` import rejection (`reason: "no runtime"`)
  - Note (2026-10-20, decision 324 §7-§8): `UzPainter.exe assets list [--parity] [--library <dir>]` (`src/procedural/cli.{h,cpp}`) prints the library's assets as one `UZP_JSON:` line, sorted by URL. `--parity` adds each status (residuals per unit and corpus ids, or the reason), the report and the certified domain. No reference alias is printed. A library that does not load exits 3. The shared resource reader refuses a `.sbsar` file of any usage before reading it: `UnsupportedProcedural{asset: <file>, reason: "no runtime"}`, revision unchanged, through the native API, the facade (also for a missing archive) and the typed import tools. Evidence: `uzp-procedural-tests assets-cli` (9 checks, `tests/procedural/test_proc_asset_library.py::test_assets_list_and_parity`); `tests/python/test_pyapi_asset_library.py::test_sbsar_import_raises_no_runtime_before_mutation`; the built `UzPainter.exe assets list --parity` printed the shipped library's empty list and the fixture library's three assets (exit 0), and `assets bogus` the usage (exit 2).
- [x] 2.6a Native resolution persistence and admission (2026-10-23): legacy canonical bytes stay pinned; mode/value/offset, aliases and unknown manifest keys roundtrip through save/reopen, with extras stripped from recipes. `RequestFor` resolves Auto, Custom/Manual and explicit TextureSet/UVTile sizes, refuses rectangles, missing context, Asset/Document and filter overrides, and checks signed offset extremes before shifting. Auto resize changes the snapshot signature. Details: `docs/architecture/05-procedural-content.md` section 7. Evidence: 59 CPU tests (`scripts/tmp/proc-resolution-final.xml`) plus 11 procedural/snapshot regressions (`scripts/tmp/proc-resolution-regression.xml`), Ruff and mypy green; GPU excluded. Parent items 2.6/3.2 remain open for SourceSubstance binding, setters, automatic mesh maps and full Tier 0 parity.
- [x] 2.6b Stored scalar snapshot source bindings (2026-10-23): native and facade `get_source()` return fresh `SourceSubstance` handles with copied scalar parameters, merged parameter edits, pinned UzPainter resource identity and explicit singleton output/resolution access. All setters use existing admission, invalidation and transaction rollback; unmatched signatures, invalid types and missing default-resolution metadata refuse. Native/facade resource URLs preserve asset versions containing `+` while native project resources retain strict SHA-256 validation. Synthetic tests independently verify stored bytes and the calibrated float32 channel readout after edits, reopen, reversion and refused transactions. Validation: 17 focused tests pass with no skips (`scripts/tmp/source-substance-focused.xml`), plus 45 distinct resource/asset/native/facade regression cases from `scripts/tmp/source-substance-final.xml`; mypy/Ruff pass. Documentation: `docs/procedural-snapshots.md`. Entries remain `pending-evidence`; default metadata, properties, presets, image inputs, general source binding and reference parity remain open under 2.6/3.2.
  - Build/manifest checks (2026-10-23): 28 capability tests pass (`scripts/tmp/source-substance-capabilities.xml`), for 90 distinct passing tests across this slice's validation runs. `zig build painter` and installed API smoke checks pass in Debug, ReleaseSafe, ReleaseFast and ReleaseSmall; the installed executable is restored to Debug. Root and distributed capability manifests match generated bytes. The private-store guard checks all 22 changed/untracked deliverables against 4,498 hashes with zero blocked files; `git diff --check` passes. `zig fmt --check build.zig build.zig.zon` reports preexisting formatting failures in those unchanged files; neither is reformatted here. This is scoped validation, not the full-suite task-acceptance gate.
- [x] 2.6c Stored generator/filter effect sources (2026-10-24): native and facade `GeneratorEffectNode.get_source()` / `FilterEffectNode.get_source()` return a fresh channel-less `SourceSubstance` over the effect's procedural, or None as documented. Parameters, pinned identity and resolution read back; `active_output` is refused (no channel, no inferred output). The filter `resolution` setter raises the documented `ValueError` (A-PYDOC substance.html) before any other check. Every other edit fails the final-state support check with `NotYetSupported` naming phase3.2_proc-generator-families or phase3.2_proc-filter-families, with the revision unchanged. Automatic mesh-map binding stays the native `BindMeshMaps`, to be wired when those owners evaluate effects. Fixture: `uzp-export-tests procedural-effects` (synthetic pins). Validation: 8 tests pass, none skipped: `tests/python/test_pyapi_effect_sources.py` (2), the `test_pyapi_substance_sources.py` export regression (2), and 3 capability conformance tests plus the source resource-id case. The first run's 4 fixture errors were a C++ string-literal typo; only those node ids were re-run. JUnit: `tmp/scratch/effect-sources.xml` and `tmp/scratch/effect-sources-2.xml`. Ruff passes; mypy shows no new errors (29 pre-existing in nodes.py). Inventory: both `get_source` entries move release-gap to pending-evidence; insertion and `set_source`/`remove_source` stay release gaps (phase3.3). Item 2.6 stays open for properties, presets, image inputs and reference parity.
  - Review follow-up (2026-10-24, independent review of 0589eaa2 found no bug): an explicit transaction combining a supported rename with an effect-source edit rolls back entirely (revision, name and parameters unchanged); deleting the effect makes its handle raise `ValueError` on read, edit and resolution while the sibling filter handle stays valid. 2 new cases pass (run, facade); ruff and mypy pass on the test file.
- [x] 2.6d Recorded source metadata, `image_outputs` (2026-10-24): snapshot entries may carry an optional `source_metadata` `{schema: uzpainter/procedural-source-metadata/1, asset: <exact pin>, image_outputs: [ordered]}` beside the unchanged signature. When it is absent, the entry, its canonical bytes, the operation key and the arguments are unchanged. A malformed member, a pin mismatch, repeats, empty names or a list without the signature's output are refused at commit and before staging, without mutation; snapshots stay immutable. The metadata travels through store -> `RecordSnapshot` -> `RecordSnapshotExport`, whose operation key and arguments add the metadata's canonical SHA-256 only when present. `assets snapshot` reads it only from the receipt's paired readback (`ReceiptImageOutputs`): both sources name the resource, `active_output` is the signature's output, and `outputs` is exactly that singleton. This fixes a reviewer's finding that membership alone widened the capture domain. The command verifies the stored list after reopen. Native and facade `SourceSubstance.image_outputs` return a copy for the current exact signature only (`SnapshotSourceProvider::ImageOutputs`, `SnapshotBackend::ImageOutputs`). Unrecorded metadata and effect sources raise `UnsupportedProcedural`; stale handles keep `ValueError`. Validation: 19 passed on the first run, none skipped: `test_proc_snapshot_recording.py` (2), `test_proc_snapshot_backend.py::test_snapshot_backend`, graph export regression (2), effect source read (2), `test_snapshot_source_export.py`, `tests/toolchain/test_snapshot_cli.py`, plus 3 capability conformance tests. A review follow-up (exact legacy canonical entry bytes, the same handle after reverting the signature) re-ran only those 2 nodes, giving 3 passed. Ruff passes, and mypy shows no new errors. No root or GPU build. Inventory: `SourceSubstance.image_outputs` moves from release-gap to pending-evidence. Docs: `docs/procedural-snapshots.md` (Recorded source metadata). Remaining risk: no live reference capture has recorded metadata yet. Image inputs, properties, presets, multioutput binding and reference parity stay open under 2.6/3.2.
- [x] 2.6e Recorded source observations, schema /2 (Decision B, 2026-10-25; done 2026-10-25: store, bridge, getters, capture and strict replay, see the notes below; parent 2.6, 3.2 and filter steps 16-18 stay open): step 1 done. Store `SourceMetadata` with optional `image_inputs`, `presets` and `properties`; an empty observation is kept distinct from an absent one; outputs-only metadata is still written as /1, byte-identical to 2.6d; /1 entries stay readable; unknown or v2-only members under /1 are refused at parse and commit. `SnapshotBackend::Metadata(request)` is scoped to the exact current signature, and `RecordSnapshotExport` and `RecordSnapshot` carry the whole metadata (idempotency hash unchanged for /1). C++ coverage in `uzp-procedural-tests snapshot-metadata` (v2 roundtrip, /1 compatibility, five refusals, save/reopen, no borrowing). Tests: 6 passed on the first run, and 11 pyapi-dependent nodes passed on rerun after a transient clang exit-5 toolchain failure. Steps 2-4 are done (sub-notes below): step 4 is the own-reference captures of 2026-10-25 and their compared replays.
  - Steps 2 (bridge half) and 3, plus review fixes (2026-10-25). The bridge (`python/uzpainter_snapshot/painter_side.py`) reads `get_preset_list()` and each `get_properties()` entry through the documented getters, and refuses a capture whose property value is not a finite int, number or string (no typed codec yet). Paired sources must agree on both. The store descriptor is strict: exactly the seven getters, `name` equal to its key, a documented `widget_type`, `enum_values` mapping labels to int, a `properties` object, and a finite scalar `value`. Native and facade `SourceSubstance.image_inputs`, `get_preset_list()` and `get_properties()` return copies of the observations for the current exact signature (`SnapshotSourceProvider::Metadata`); an empty observation reads as []. `properties.Property` is generalised: a recorded handle re-reads the descriptor for the source's current exact signature at every call and raises `UnsupportedProcedural` otherwise; `==`/`hash` use a source/channel/name key; `BakingParameters.set` refuses it with `TypeError` before dereferencing a spec (reviewer P1). Baking handles are unchanged. Inventory: the three getters move release-gap to pending-evidence. Tests: graph export regression (2), snapshot-source export (6), baking (13 in that file), 3 conformance, native metadata (with descriptor and value refusals), bridge 39 and probe provenance all pass. Build failures seen during this step: twice `clang exited with code 5` with unparsable diagnostics after shared-header changes, with a Windows low-virtual-memory event and 17.8 GB of free commit while another session's reference program held 39 GB (an indication, not proof; reruns of only the failed nodes passed); once a real `-Werror` missing-field initializer (fixed). Native receipt extraction and the /2 CLI followed (next note); the reference capture was done on 2026-10-25 (notes below).
  - Step 2 native (2026-10-25): `ReceiptSourceMetadata` keeps `ReceiptImageOutputs`' checks (resource, singleton output, active output). It also requires the two paired sources to be identical in canonical JSON, so the sign of zero and int versus double count. Their `parameters` must equal the request's effective parameters as the signature encodes them: `ParamJson` encodes numbers by value, so a readback double 15.0 and the signature's 15, or -0.0 and 0.0, are one identity, and a string never equals a number. The coordinator review asked for canonical comparison of parameters; doing so exposed that raw readback JSON would have refused every real capture with an integral float parameter (for example 15.0), so the signature codec is used instead. It takes `inputs` (an observation, possibly empty) and, when the bridge observed them, `presets` and `properties`, validated strictly; an absent member stays absent. It never requires `resolution.value == 128` or property names equal to parameter names. `UzPainter.exe assets snapshot` now stores this full `/2` metadata and verifies `SnapshotBackend::Metadata(request)` after reopen. Review fixes: `enum_value` returns the full int64 (regression with 2147483648); fixture builds use `-j4` (tests/python and tests/export conftest), and no clang exit-5 has occurred since. Tests: native metadata with 7 receipt checks and the 3 snapshot CLI preflight tests (4 passed), plus graph export and baking (15) and snapshot-source export (6). The reference capture followed on 2026-10-25, once the lock was legitimately free (notes below).
  - Snapshot bind route, software slice (2026-10-25, prerequisite of step 4): `UzPainter.exe assets bind-snapshot <project.uzp> --request <bind.json>` binds a snapshot already stored in the project to a fill layer channel. The request is closed: exactly `signature_sha256`, `node`, `channel` and a required `resolution_override`, where null means deliberately absent and otherwise exactly `{mode, value, log2_offset}`. Nothing is inferred from the effective size. Before any transaction it checks the exact snapshot entry (`SnapshotProblem`, `RequestFromSignature`, backend `Stored`; no preset, no image inputs, one named raw F32 scalar output). It also checks the target: a fill layer outside masks (fill effects are not claimed), split source mode, and an active User L32F channel of the owning stack. The reference carries the complete signature: pin, every parameter, output id. The context comes from the target's own set through `SnapshotUseContext`, extracted from the provider with unchanged behaviour. `RequestFor`'s hash must equal the request, and the provider must serve the candidate; metadata is not required, so legacy and /1 entries bind. `SetGrungeSource`'s body moved unchanged to `SetFillProcedural` (admission.cpp, beside `SetEffectProcedural`), because `UzPainter.exe` does not link grunges.cpp; `SetGrungeSource` delegates to it. The operation key includes the base revision and the full override (A->B->A rebinding is a new operation). The command is a no-op only when the complete bound reference is identical. After commit it saves, reopens and verifies the reference, the signature, the served raster and any recorded metadata. Found while testing: about 20% of runs lost the buffered `UZP_JSON` line at process exit while keeping exit code 3, so `Print` now flushes. The cause of the exit-time loss was not diagnosed further. Tests (each node passed once after its last fix): `tests/python/test_bind_snapshot_cli.py` (3: usage; public-API target with getters after reopen, 0->1->0, nominal Auto [256,256]/0 kept, null again, no-op repeats; 19 refusals with unchanged file bytes); provider regression `test_snapshot_source_export.py` seeds 7 and -2^63 (2); `test_proc_grunge_families.py::test_domain_refusals_come_before_mutation` (1, delegation); `tests/toolchain/test_snapshot_cli.py` (3, flush). Ruff and mypy pass on the test file. Fixture: `uzp-export-tests snapshot-bind` (two authored synthetic snapshots plus effect/mask refusal targets; test values only). Docs: `docs/procedural-snapshots.md` (Binding a stored snapshot). The step 4 capture and bind followed on 2026-10-25 (notes below); 2.6, 3.2 and parity stay open.
- [x] 2.6f Review decision 362 for Filter-only project-private source observations. Accepted 2026-10-25 by the coordinator after control and Claude review: closed schema, reserved provenance-only observation family, complete current-state context and strict no-plane/mesh-only V1 domain. Initial fixture/importer remains test-only, diagnostic and non-executable; original snapshot-backed fixture is preserved. Snapshot schemas /1-/3 and decision 361 fill behavior remain unchanged. Design/implementation of 2.6g proceeds under the next scoped brief; capture requires passing authored store/importer tests and specific coordinator authorization. Items 2.6g-2.6j and parents 2.6/3.2 remain open.
- [x] 2.6g After decision 362 is accepted, implement the separate immutable observation store and current-effect lookup: role Filter, project UUID, complete procedural reference, authored recipe/input hashes, effect position and preceding content state, mesh/import identity, channel/resolution and evaluation settings, capture provenance, typed parameters, complete observed ResourceID and image_outputs. Reject malformed, conflicting, foreign, stale and mismatched entries; preserve observed types and absent versus empty values; no raster, output mapping or executable admission is inferred. Validate authored roundtrips and refusals before any real capture.
  - Progress (2026-10-25, the coordinator's scoped 2.6g brief; open). The remaining current-effect lookup portion of 2.6g (the dynamic current context and `ObservedFilter`) is scheduled with the next 2.6h implementation slice, together with the importer, the positive getters, the lease and the recipe guard; 2.6g stays open until that lookup is fulfilled. Core: `IsObservationAsset` (any `uzasset://observation/...`, whatever its id and version) and `IsObservationPin` (`uzasset://observation/<64 hex>@1`), plus public `ProceduralRefToJson`/`ProceduralRefFromJson` over the manifest's own codec. Store (`src/store/filter_observations.h`): the closed namespace with typed canonical keys (`WriteCanonical` keeps int versus double and the sign of zero). The structural check covers members and types, recomputed keys, project UUID, internal links, references that are the core codec's complete serialization (unknown keys kept), a stored `context.project` that is a complete historical manifest (round trip through `ProjectFromJson`/`ProjectToJson`) without the namespace, and a mesh census naming that projection's `mesh.resource`. It never compares an entry with the current project, so a stale entry commits. The check runs at commit, in integrity (per revision) and at bundle import; the paint walk skips only the top-level namespace. Family-wide refusals, independent of any registry: seam `Select`; admission (`RequestFor` before parsing, `Admit`); `AssetLibrary` records, aliases, `Find` and `Resolve`; the snapshot backend; HLSL `Register`, `Find` and `CandidateRefusal` (covering `Refusal`, `Kernels`, `EvaluateCandidate`, `EvaluateReference`); `SnapshotProblem` and `StageSnapshot` before any write. `ReadProcedural` denies every legacy getter and setter for the family. Tests, all green once (the 5 procedural nodes reran after one test compile fix): store `filter_observations` (a valid namespace; foreign, unknown member, rehashed descriptor, zero sign, reference asset-only/mistyped/missing preset, nested namespace, census contradiction, missing core member and other schema of the projection, bool/array parameters, rebound and dangling bindings, one context one entry; a stale entry commits and reopens clean under full verification; a foreign one is refused at commit; a corrupt older revision is reported as `filter_observations` while the current one opens; `RecordSnapshot` and `SnapshotProblem` refuse the family); procedural `observations` mode; library refusals of an observation record and alias; native and facade getter refusals on an unbound host, generator and Filter, revision unchanged; regressions seam, library load, store planes binding rules and round trip, effect sources. 2.6, 3.2 and parity stay open.
  - Current-effect lookup completed (2026-10-25; supersedes the open status of the initial store checkpoint above). `CurrentFilterObservationContext` uses an explicit project snapshot, the authoritative store UUID, the complete project projection and independently read mesh bytes with hash/size/MIME checks. It rejects every dependency outside the no-plane, mesh-only V1 domain, including active geometry masks. `ObservedFilter` validates the structural namespace, complete references, binding position, raw/core parameter agreement through `ParamByValue`, and the recomputed current context before returning optional raw observations. No legacy fallback or executable admission. Authored tests cover prospective lookup inside `Submit`, stale/restore, absent versus empty, typed doubles and signed zero, direct domain refusals, and `Submit`/save/close/reopen with a fresh lookup and unchanged entry key. Ruff/mypy/diff checks passed. The single new provider node passed in 7.13s after fixing an omitted header include, Zig libc++'s ambiguous `std::unexpected` spelling and a signed/unsigned ID comparison; only the failed node was rerun. The eleven green store/family nodes from the initial checkpoint remain applicable. This completes 2.6g only; importer/getter/capture/replay acceptance and parents 2.6/3.2 remain open.
- [x] 2.6h Implement and validate the diagnostic fixture/importer and the three observed Filter getters from an independently captured, validated receipt. Keep observational IDs provenance-only and every unsupported mutation/evaluation refused; never fake Admit/CanEvaluate or relax RequireSupported. Require atomic refusal, save/reopen and lifecycle/context checks. The existing synthetic fixture and replay expected values cannot supply the captured parameters or identity.
  - Software slice validated (2026-10-25; real capture pending). The test-only `filter-observation-base` mode exports one authoritative projection and verified mesh metadata; checked file writes cannot report success on failure. The closed importer rechecks UUID, base hash, mesh bytes, explicit target IDs, descriptor pins, complete canonical host/Filter state and expected prospective projection in one `Submit`; it requires the shared `ObservedFilter` lookup to succeed before commit. Recipe content hashes are recomputed. Python `build_payload` is shared by synthetic tests and admitted captures, with corpus membership, receipt bytes, full envelope, authored inputs, successful state operations and paired typed getters checked. Its CLI writes private payloads and emits only sanitized status/counts. Filter getters retain weak OpenProject leases, typed complete references and entry keys; setters validate raw descriptor types before refusal. Pending project-metadata edits make getters stale inside a transaction, exact restoration restores access, rollback restores the revision, and old handles refuse after reopen. Recipe dump/rebuild refuses observation provenance. Fourteen distinct native/importer/recipe/store regression nodes passed after their last applicable fixes; the four affected observation nodes passed again after replacing the interim builder with `build_payload`. Forty-five new CPU cases and two provenance checks passed; Ruff/mypy/diff checks passed (the existing facade mypy baseline is unchanged). The independent control recipe uses plane256, User0 L32F, pinned OCIO, fresh uniquely selected versioned resources, explicit neutral geometry and UV; symmetry is inapplicable in UV under the documented API. Nonempty image-input slots, ambiguous resources and types outside the decision 361 codec refuse. This is software evidence only: 2.6h remains open until a fresh admitted capture is imported and validated; old snapshot-backed steps 16-18, parents and capabilities are unchanged.
- [x] 2.6i Author the bounded own-reference Filter observation capture through documented public APIs with versioned resource and authored content, paired readbacks and save/reopen; capture typed parameters, complete ResourceID and image_outputs without reading replay expected values. Record only a fresh project-private fixture under the existing ownership/lock protocol; keep values and receipts private, publish permitted hashes/counts only.
  - First bounded attempt (2026-10-25) refused by preflight, not admitted. The committed request `d43200f9` ran once in owned reference PID 38584 after clean ownership/endpoint/envelope checks, under lock 1386; the process ended and release 1387 was confirmed before token cleanup. Recorder exit 0 and a structurally valid record do not establish successful setup: state steps 8 and 9 failed unique resource selection, so the Filter was never created and later operations cascaded. The failed inbox and log remain private; no native fixture or import was made. Selection diagnostics now report sanitized match-count, missing-version and missing-URL classes separately, retaining exact context/name matching and the version requirement; ten affected CPU checks and Ruff/mypy/diff checks passed. Public documentation makes `ResourceID.version` optional and gives `Resource.identifier()` no version-selection argument. A separate read-only catalog diagnostic (own PID 123092, lock/release 1394/1395) established zero host search results and one Filter search result with the correct context and nonempty version/URL, but a different exact name. Private report file SHA-256: `ab6e751f32ba73cc2f9b50a37ca98cb83d8b1eea7a7ca645f9217d6197d8042`. The authored queries need correction; no identity is guessed, no first result is selected and no failed record is promoted. No recapture or real import has passed yet.
  - Selection correction (2026-10-25). A second read-only owned session (PID 101588, lock/release 1404/1405) confirmed that the documented `u:substance` catalog contains exactly one match for the already authored host context/name, with version and URL. The original internal-name `n:` query returns zero. The existing Filter query returns exactly one total result with the authored GUI name, context, filter usage, version and URL. Private diagnostic SHA-256: `195c6344757f149cca37734096816336adb61274bbd6b287863ff88d782600f3`. The host retains exact internal-name selection from the documented catalog. A separate closed `gui_name` mode selects the Filter only after total-result uniqueness and exact public GUI/context/usage checks; mixed modes and incomplete identities refuse. Both modes compare all four identity fields after binding. The importer preserves complete private identities and typed paired equality without copying discovered names into the public recipe. Regenerated request SHA-256: `6fe3f73d04a9e6a1dd9a2177e6d00e751df8dd7bc095032a637585451765b79f`. This is a corrected recipe, not a successful capture or parity claim.
  - Corrected capture admitted (2026-10-25; code `176b46e9`). One owned reference session (PID 99020, lock/release 1423/1424) completed the corrected request with 17 successful state operations, 24 readbacks per condition, zero raised exceptions and exact paired readbacks. Envelope precheck accepted the request-qualified OCIO reference relation; only the owned process was stopped, endpoint disappearance and release were confirmed before token cleanup. The admitted inbox was removed and the initial failed inbox preserved. Public manifest SHA-256: `593fa13a078dc417422816da2ec94dca5e647a22c0f24aaa5bb229a05950ecc3`; private record SHA-256: `ab68b9af7f7f35e71e34ff27cdc17836d9036a58502ac37d5743df1e511aec29`; environment SHA-256: `f992aecae9e891e944be10ebe2509fc143a249d3e3484843fe618754e1367d8d`. Root independently verified both admitted references and public guard acceptance (zero blocked files). A native private base exists, but payload construction exposed an envelope-policy bug: it accepts only current/equivalent Legacy hashes and rejects the valid decision 309 OCIO reference relation. No payload/import/replay succeeded yet; the existing capture must be reused after the shared policy fix, without recapture or gate promotion.
  - Receipt preflight corrected (2026-10-25). The shared offline envelope check reuses decision 309: an OCIO request always needs admitted matching OCIO references and a current host/build; a Legacy hash cannot bypass that relation, and absent or conflicting references refuse. The importer passes the actual store and preserves authored recipe, settings, defaults and paired typed checks. A second real preflight failure came from the independently authored UV expectation: the recorder's existing `describe` calls recursive `dataclasses.asdict`, so nested transformations have no `class` member. The expectation and synthetic fixture now match that serializer, with a regression executing the recorder's actual serializer on authored dataclasses; extra fields and altered UV values still refuse. Recorder, request and captured bytes are unchanged. Sixty-three importer CPU cases and thirty selected envelope cases passed; mypy/Ruff/diff checks passed. Root independently ran the complete builder against the admitted capture and existing private native base: it succeeds with two descriptors, without writing or importing them. Actual native import, reopen and compared replay remain pending.
  - Real V1 import and replay completed (2026-10-25; supersedes the pending statuses above). The shared admitted-payload CLI and native importer consumed the existing admitted capture without recapture, committed one entry with two descriptors, then saved, closed and reopened the private fixture. Its closed bytes hash to `01212db51de01df60574eee983e47fb59b1d63a2448600eb42c0dc24392d0b09` (106496 bytes, no WAL). `tests/python/test_filter_observation_capture_replay.py` derives expectations only from the admitted record and compares all three Filter getters in both conditions through each API. The facade passed first; the native run initially matched all six values and refused all three old handles, but lacked monitoring events for implicit native property access. Commit `ae45b4bc` indexes native accessors; the native replay calls that same getter explicitly so only a successful real C_RETURN earns trace evidence. Ten CPU monitoring tests pass, including no credit for indexing, implicit access or a raised refusal; Ruff/mypy pass. No manual credit or empty-trace exemption was introduced.
  - The single failed native replay was rerun once: six of six values equal, three of three old handles refused and six nonempty compared-output traces. The previously green facade result remains applicable to the same fixture and pyapi binary `fdc13a8b4a03e3f12c3dff1d5dfa65a0ff67494b42605dac8c6d5420275449fb`; both APIs now pass. Native replay JUnit SHA-256: `f47f9ea45b0aa16207e5256262e54497d4268254effda72b91dceefd19b9d0fa`; private report SHA-256: `5a46294c87d6e9c77ead75319a9b76a4d33aad3eb5c0438d51d390816e8cec90`. This completes 2.6h and 2.6i for the independent OCIO256 no-plane V1 control. The old Legacy128 snapshot-backed Filter context differs; 2.6j, parent 2.6/3.2, capability promotion and effect execution remain open. This is scoped evidence, not a green full-suite result.
  - Evidence retention (2026-10-25). `python -m tools.parity.preserve_diagnostic_evidence` preserved both closed native replay reports before another pytest run, checking their pinned source hashes, copied bytes, unchanged source inventory and ZIP roundtrip. The new archive remains private: two files, 1052 source bytes, SHA-256 `ed7bf8f40d744587d71147e82ca4a694cc2288a69acb66c9b6483485448cee45`. The reusable helper creates no directory, never overwrites an existing destination, refuses repository paths and links, and prints only status/counts/hash; a failed partial archive remains identifiable and is not reported as complete. Ten authored tests cover roundtrip, refusals, changed sources and sanitized errors; Ruff/format/mypy pass. Original reports and earlier scratch helpers are preserved.
  - Durable V1 fixture helper (2026-10-25 local): `tools/parity/filter_observation_fixture.py` replaces the reusable scratch construction flow. It copies a hash-pinned closed private base into exclusively reserved private outputs, invokes explicitly pinned native binaries, derives IDs from the native projection, uses the shared admitted-payload validator and verifies open/save/close/reopen. Source hashes and closed-state checks run before and after, including failures; partial outputs and private diagnostics remain preserved and cannot be reused. The pyapi runner accepts the absolute-path script without the pytest-only WORK argument. Fifteen mocked boundary tests, Ruff, format and mypy passed; root/control static review passed. The reported two observations are paired imported recordings, not six getter comparisons or a new real replay. Existing real V1 evidence above remains the acceptance evidence; the original scratch helper is preserved.
- [x] 2.6j (2026-11-02, decision 392; see "Original-H import and strict 16-24 replay") Compare both recordings of Filter steps 16-18 strictly against the independent observed fixture and retain the existing 19-24 restrictions. Trace compared outputs only, excluding fixture bookkeeping; any later capability promotion needs decision 112 evidence and coordinator review. None of 2.6f-2.6j closes parent 2.6/3.2, certifies a procedural family or admits effect execution.
  - V2 contract accepted (2026-10-25 local, decision 363): `docs/filter-observations-v2.md` defines explicit namespace dispatch, real snapshot host, original empty Paint, complete typed projection and authoritative inventory. Historical structural validation is pure; current lookup uses one locked inventory and the same Project. Store validates serialized links without a procedural dependency; every live lookup and the gated importer enforce the complete RequestFor/signature relation. The closed paired-scalar-rgb-to-user0-frozen-host-v1 relation preserves authenticated frozen output, not a reconstructed intrinsic operand. Trusted native proof must check actual raw upload and full-chain bits plus every sample's finite, bitwise readout fixed-point property. Historical H provenance remains honest; fresh F must supply the exact setup-once/probes-twice lifecycle and complete context. Claude owns native software and authored tests; no real V2 capture/import, old16-18 comparison, capability or parent completion follows from contract acceptance alone.
  - V2 store/provider software (2026-10-25 local): explicit V1/V2 dispatch, closed V2 capture/entry/context/proof shapes, pure complete historical inventory validation and current Filter lookup over exactly one authoritative inventory are implemented. The real host snapshot keeps /3 metadata; no observation host alias or executable Filter is introduced. Pure snapshot request guards moved to `src/procedural/snapshot_request.cpp`, shared without linking the store to procedural evaluation. Review added explicit Filter preset/image-input/scalar-domain refusals, including an input naming an already inventoried mesh. Authored tests cover typed values, closed schemas, historical stale save/reopen, complete census, corrupt active/inactive bytes and resources, foreign UUID, partial observations and prospective rollback without deadlock.
  - Validation: 12 focused nodes green on final code: three initial regressions, three rerun nodes and six real snapshot-provider reopen/bundle regressions. The store case-list wrapper executes all 24 native store cases; the V2 procedural case contains 19 checks. Initial failures were a test lambda capture, a missing link dependency and the shared fixture's non-normalized `__FILE__` path. A procedural build then reported success without relinking after a header edit; changing its include comment forced compilation. That incremental-build anomaly remains undiagnosed; no cache deletion or weakened assertion was used. Root verified all 15 final source hashes and seven log hashes; Ruff/format/mypy passed. Rerun JUnit SHA-256: `a26f68e7a43a55553103f0bf6992497f1df4db503be292b44f3b678e40aba03b`; provider JUnit SHA-256: `fe96ce6809a172b9b59854b14a098d32676fca129277186781ba80683198386e`. Synthetic proof records establish structural validation only; actual native proof and fresh F evidence remain subsequent work, with 2.6j and parents open.
  - V2 native proof (2026-10-25 local, decision 363). `RunFrozenHostProof` evaluates a copy with only the Filter removed; initial Paint remains. A cold real provider/DAG and CPU tile store expose source, uploaded and final bytes, one upload and zero projections. The proof computes finite/readout-fixed-point, raw-upload and full-chain mismatch counts, verifies inventory before/after and preserves the prospective project. The record pins SHA-256 of the current proof header plus implementation and the complete executing binary; the Python driver checks both independently. Nonfinite values remain bit-unchanged through raw upload and produce nonzero refusal counts; the store does not accept such evidence. The owning Document revision check belongs to the gated importer.
  - Validation: the authored proof node and six real snapshot-provider reopen/bundle regressions passed (7 nodes, no failures or skips). Cases include fixed-point boundaries, signed zero, the non-fixed 2^-26 sample, nonfinite samples, corrupted host bytes, unknown profiles, Paint content, cold reruns and stored evidence after reopen. Ruff, formatting and mypy passed; root verified all six source hashes and both result logs. Binary SHA-256: `5138db486678e676c8916f6b0a95227d16a2b4e128bd5e07ef4204406ab4d6dd`; validator code SHA-256: `f54c5f13c897397f56abf9b216023589c5e24c4b26ac8990e32218ee38819fae`; JUnit SHA-256: `7273d141c0d6effaa841aec056dec50d5a6f38ca9815847ac46c35d896078d2b`. This is authored-vector evidence only: real H/F, V2 import, old steps 16-18, capability promotion and parent acceptance remain open.
  - Authoritative inventory foundation (2026-10-25 local; decision 362 option 2, not V2 acceptance). `ProjectStore::ReadObservationInventory(project)` holds the store mutex once; the container-level core serves commit extensions already holding it. The UUID comes from container metadata. The census validates the complete project and typed canonical roundtrip, actual paint/snapshot holders, every retained snapshot, plane references and versions, roots, listed chunk hashes/bytes, sparse zeros, reconstructed raster hash/size, and all manifest resource bytes/MIME/size. Staged rewrites under the same version ID are rehashed; no version cache hides them. Only `created_revision` is excluded from semantic row hashing. Historical observation integrity and current operational validity remain separate; V1 and snapshot schemas /1-/3 are unchanged.
  - Review caught a caller-supplied UUID, unchecked staged row fields and signed UDIM overflow; the final implementation derives identity from the container, validates rows before allocation/division and computes UDIM in int64 after range checks. Authored tests cover staged corruption, missing listed bytes versus sparse zeros, same-version rewrites, retained inactive snapshots, row ownership and extreme tile values, typed signed zero, resources, commit-extension locking, rollback and reopen. The first build passed. Ten focused regressions passed; the new case and case-list wrapper initially failed because the test expected an unchanged census after inserting a root layer. Positional reference paths correctly change, so the test now requires a changed hash and unchanged plane versions/chunks/bytes. Only those two failed nodes reran, both passing: 12/12 focused nodes green, including all eight plane cases, roundtrip and V1 observations. Ruff/format/mypy and diff checks passed. Final store-test binary SHA-256: `d588cdc1ffb3c4484db80cbebd557580b97dcd14429fb1fb763b847e1b7a01f3`; rerun JUnit SHA-256: `3dd830d248a4c64ba0854ab1720bc2209deb8131e4ff3a6cb8db445168a59b0a`. No V2 provider/importer, capture, old16-18 comparison, gate or capability is accepted by this foundation.
  - V2 internal transaction component (2026-10-26 local). `filter_observation_import_v2.h/.cpp` is compiled only into export tests; no production CLI or facade accepts an import payload. The F context has no public constructor because the complete contextual recorder and effective-settings gate do not yet exist. Authored tests construct that context through a test-only friend. H validation checks the real receipt/request/export shapes, round and role hashes, typed /3 metadata, native-precision paired scalar/RGB bytes and the snapshot raster. Historical null H environment/binding is supported; an unimplemented nonnull representation refuses. The context hash comes from validated readback. Legacy environment values accept only null or empty strings, and scalar override comparison preserves Python int64 equality without conversion loss.
  - One `Submit` binds the verified H UUID, metadata, plane, version, chunk root, raster hash and size to the prospective host; computes native proof; rechecks revision, projection and inventory; and requires `ObservedFilter` before commit. The operation key covers all typed inputs and the expected revision. Its returned entry key is persisted in the operation outcome, so retrying A after removing its binding or importing B at the same UID still returns A without changing B. Independent review corrected incomplete operation identity, stale H reuse, missing receipt/export joins, numeric precision loss and replay incorrectly reading the current binding.
  - Validation: the final native node passed all 55 authored checks; the unchanged no-production-route node passed in the earlier run. Mypy, Ruff and formatting passed. Final binary SHA-256: `5578fde57649e0475c1b26b1b56e2d92133918a346cc68ceb13b2f856706fb21`; final JUnit SHA-256: `a5692ee2d1a527b71119e42966f0a4caef05a2971f8a671537571712faf350a9`. Earlier failures remain in `tmp/scratch/rev357-*`: ambiguous helper names, mishandling stored outcomes without a transaction result, and a test that expected a census refusal when a changed chunk root correctly caused the preceding projection refusal. The latter now exercises both predicates separately without weakening either. Only affected nodes were rerun. Real H/F acceptance, contextual F recording, steps 16-18, capabilities and parent items remain open.
- [x] 2.6 Implement `SourceSubstance` facade semantics of `05-procedural-content.md` §7, including `ResolutionOverride` constraints and automatic mesh-map binding by usage with loud failure on a missing or invalid map — checked as a recorded scope split (2026-11-08, decision 393 point 1; see §8). Evidenced here: `get_parameters`/`set_parameters`, booleans as int, `get_properties`, `get_preset_list`, the `image_inputs`/`image_outputs` lists, `active_output`, `resource_id`, `resolution` (`ResolutionOverride` constraints, Filter restriction, Auto following the texture set), the observed Filter getters, and mesh maps bound by usage with a loud failure (`BindMeshMaps`, decision 329). The unservable-value refusal before mutation is authored evidence, not recorded. Moved, not done: `apply_preset`, the image-input `get_source`/`set_source`/`reset_source`/`remove_source`, `output_mapping` and `mask_output` belong to `phase3.2_source-graph-presets-inputs` and stay release-gap.
  - Real capture, replay baseline and metadata /3 (2026-10-25, decision 361). Capture: under the reference lock (seq 1267/1268), in UzPainter's own Legacy the reference program (stopped afterwards), explicit toggle 0 and 1 were captured with `assets snapshot` into one project UUID. The initial signature was bound with the nominal override read back in that capture's receipt. The closed project is a private derived blob (bab09b8b..., 225280 bytes). The held/fresh Property probe was recorded and admitted (9323cd9e): the held value follows the fresh one. Replay (`tests/python/test_snapshot_capture_replay.py`): the recorder's own serializers run through the facade, extracted by AST; node step 3 maps to uid 6. Recording 1 is replayed, then the project is saved, closed and reopened before recording 2, with typed comparison and private diff files. Held-property: exact. Single-output 6-58 and booleans fill 7-15: exact, except two differences that are reported, never normalized: `resource_id`, which is the internal pin, and an integral-float->int loss in `get_parameters` (`TYPED_PARAMETER_LOSS`, step ids only). This baseline was taken before /3, on the immutable /2 fixture. A facade gap found this way is fixed: `SourceSubstance.resolution.value` is a list, as observed. Metadata /3 (decision 361): optional `typed_effective_parameters`, the raw paired `get_parameters` map (int64, finite double or string; keys and by-value values equal the unchanged signature, `store::ParamByValue` cross-checked against `ParamJson`), and `observed_resource_id` {url, context, name, version} from the bridge's new `source.resource_id` (65095c00, router). The URL must be the request and the pin's SHA-256. /1 and /2 bytes are unchanged; /3 without either member and /3 members under /1 or /2 are refused; entries stay immutable. `bind-snapshot` binds the typed map. `SourceSubstance.resource_id` returns `uzpainter.resource._ObservedResourceID` or facade `resource.ObservedResourceID` for the exact current snapshot when recorded, and the pin only when legitimately absent (`SnapshotSourceProvider::Observations`). Errors propagate. The observed id is provenance only: native consumers refuse it by type and the facade raises `ValueError` before any change. Tests, each passed once after its last fix: snapshot-metadata C++ (1 node: /3 codec, receipt, refusals, immutability, reopen; rerun once after a test variable-name clash), bind CLI (4, including typed bind, observed/pinned identities and provenance-only refusals), replay (4, including the exact-integer helper), snapshot-source export seed 7, graph export run/facade, effect sources read run/facade, 3 capability conformance tests. Ruff/format/mypy are clean (facade mypy count unchanged). The /3 capture and its strict replay followed (next note); 2.6, 3.2 and parity stay open.
  - /3 capture and strict replay (2026-10-25). Taken under the reference lock (seq 1276/1277), in UzPainter's own Legacy the reference program (PID 101672, stopped afterwards; another session's reference program had been waited out, not touched). The exe was built at fba92c2e with the /3 bridge. Explicit toggle 0 and 1 were captured with `assets snapshot` into a new private project; both signatures match the /2 capture, as by-value signatures must. The receipts carry `source.resource_id`. The initial signature was bound with the receipt's nominal override; the bound source reads 4 float parameters of 7 and an `ObservedResourceID`. The closed project is a private blob (3ef6845e..., 225280 bytes); the /2 fixture is unchanged. `tests/python/test_snapshot_capture_replay_v3.py` runs the legacy replay unchanged (recorder serializers by AST; node step 3 to uid 6; recording 1, then save/close/reopen, then recording 2). It applies a strict typed comparator with no known-difference sets. Single-output (53 steps), booleans fill (9) and held Property (7) are all exact in both recordings, `resource_id` and parameter types included: 3 passed on the first run. Scope: these three probes' fill-source steps only. The booleans probe's filter steps keep their own replay, and nothing here closes 2.6, 3.2 (other required goldens) or parity. Capability promotion follows the coordinator's review of this evidence.
  - Coverage map of the compared replays (2026-10-25): `source-substance-single-output` steps 6-58, 53 operations per recording; `source-substance-booleans-filter` fill steps 7-15, 9 per recording, and filter steps 19-24, 6 per recording (`tests/python/test_pyapi_effect_sources.py`); `source-substance-held-property` steps 6-12, 7 per recording. Each fill step is compared in r1 and r2, so the strict /3 replay compares 138 operations, all exact. The legacy /2 baseline keeps its two reported differences. Gap: booleans filter steps 16-18 (`get_parameters`, `resource_id`, `image_outputs` of the Blur filter source) have no compared replay. They need recorded observations of an effect source (a new decision and capture domain), not values taken from the probe readbacks. Hash-only capture references are versioned in the two replay modules (`CAPTURE`).
  - Decision 112 trace of the strict /3 replay (2026-10-25). `test_snapshot_capture_replay_v3.py` runs through the router's `snapshot_replay_trace.py` (2f070d69): one output mark per recording and step; node lookup, setup and save/close/reopen are bookkeeping. It compares all 138 outputs before `check_trace`. `tools/capabilities/tier0-trace.json` gains `facade/snapshot-v3/<probe>` for the three probes (21, 31 and 50 symbols, written once with UZP_UPDATE_TIER0_TRACE=1; 3 passed). The mechanical manifest reconciliation promotes 18 entries pending-evidence -> supported: the reference program and native `SourceSubstance` plus its traced getters and setters (active_output, get_parameters, get_preset_list, get_properties, image_inputs, image_outputs, resolution, resource_id, set_parameters), and `Property.properties`. It extends tier_evidence on 44 already-supported entries (modules, classes, Property getters, ResolutionOverride/Mode, ResourceID, ChannelType.User0, layerstack lookups the facade calls internally). `Property.properties` (both packages) becomes supported in context `any`, because a recorded snapshot source returns the observed meta properties. Baking parameters keep the decision 323 release gap in a new context `baking-parameter`, and the conformance recipe moves to it. Not promoted: `_ObservedResourceID` (private), bookkeeping and node lookup. Capability conformance: 5 passed. Scope stays the fill-source subset; 2.6 and 3.2 stay open.
  - Note (2026-10-23): public value-type slice implemented in `python/uzpainter_facade/procedural.py` and the native enum binding. `ResolutionMode` aliases/numeric construction and `ResolutionOverride` constructor/assignment constraints match all 46 readbacks in both admitted `tier0/api-probes/source-resolution-values` recordings. `tests/python/test_pyapi_procedural_values.py` replays the authored probe against the embedded facade and verifies failed assignment preserves the value and project revision. This does not close SourceSubstance wiring, automatic mesh-map binding, automatic resolution evaluation or Filter restrictions; 2.6 and 3.2 stay open.
  - Provenance: approved A-PYDOC `uzpainter/source/index.html` supplies the public declarations; the authored documented-API probe supplies observed behavior under decision 112's compared-replay evidence rule. Private golden SHA-256 `8cd7e15c9a9f17e741be314697e79559b114d6b03af3b52e145813ce1e1c2e39`; environment SHA-256 `cea2c0ea70d360ca25aa565a1cdc8b8c5835c2101ee9fa01637814663cbb9478`. No shipped Python implementation, procedural asset or constructor-to-setter inference is used. Capability evidence is generated from the exact replay's real trace.
  - Field evidence completion (2026-10-23): the tracer now indexes instance-only dataclass fields and records real reads/assignments, public validation errors and aliases while excluding unsupported refusals and constructor assignments. A reproduced regression showed false field evidence from inherited private constructors and unindexed subclass constructors; matching the caller against the instance MRO fixes it. Patches restore the original class methods. The 46 readbacks still match both private recordings, and all three ResolutionOverride fields cite the compared trace. Two newly inventoried baking-event fields remain pending-evidence. Validation: 80 tests passed, none skipped, covering the tracer, embedded procedural values, capability conformance, P22B routes and capabilities; mypy and Ruff pass. JUnit: `scripts/tmp/resume-procedural-trace.xml`. Items 2.6/3.2 and task acceptance remain open for full SourceSubstance semantics and their recordings.
- [x] 2.7 Implement the Tier 2a certification harness over the §6 matrix with private-store fetch, `oracle_unavailable` on a missing blob, and report output under `parity/reports/phase3/`; it keeps the calibration set and the held-out set apart (a held-out hash list committed before calibration, fitting tools that cannot read held-out blobs, both sets reported separately; decision 222)
  - Note (2026-10-19, permitted early slice under SUP-014; not acceptance): the harness core exists in `tools/parity/proc_cert/`, under decision 303. It has a hash-pinned `batch.json` with separate calibration and held-out roots; an audit-hook fence that refuses fitters and candidates any access to the store, the held-out root and the reports; `oracle_unavailable` for a missing blob; bit-exact per-case outcomes; a held-out set spent on the first candidate it is revealed to; and deterministic hash-only reports. Still open: the §6 matrix check, float (EXR) oracles, real batches under `parity/manifests/phase3/` and reports under `parity/reports/phase3/`, and an OS-isolated fitter worker (decision 303, risk 1).
  - Note (2026-10-20, decision 324 §9): the slice is complete for this item. The §6 matrix check (decision 303 §7) and the float oracles (decision 305) are in the harness. Reports now default to `parity/reports/phase3/proc-cert/<family>__<id>@<version>/<pin16>.json` and batches live under `parity/manifests/phase3/proc-cert/`; the repository guard checks both: hash-only content, the harness's outcomes, no file path. Evidence: `tests/parity/proc_cert/test_proc_cert_harness.py` (matrix, store fetch, `oracle_unavailable` on a missing blob, held-out fence and spend), `tests/parity/proc_cert/test_proc_cert_reports.py` (6 tests: the defaults, a certified report and its batch pass the guard, a residual report is committable and still a failure, a report naming a path or breaking its shape is refused, a malformed batch is refused) and `tests/parity/test_guard.py`. The family batches themselves are recorded with the phase3.2 families; decision 303's OS-isolated worker stays deferred (its risk 1: reviewed fitter code only).

## 3. Tests
- [x] 3.1 Seam tests: no backend can serve → `UnsupportedProcedural` and the revision does not advance; no similar asset is substituted
  - Note (2026-10-20, decision 324 §10): the seam is wired into a document edit. `src/procedural/admission.{h,cpp}` has `RequestFor`, `Admit` and `SetEffectProcedural`, which run before the edit's `ProjectStore::Submit`. The `admission` case (`tests/procedural/test_proc_backend_seam.py::test_edits_refuse_before_mutation_and_reopen_identically`, 23 checks, CPU) uses a stored project with a generator effect. An asset the library holds that has no snapshot and no certified family is refused (`no snapshot and no certified family`), and so are an unheld version and a reference asset (`pinned version not in the asset library`). Each refusal leaves the revision unchanged, opens no transaction, and stores nothing. The family registered for the certified asset is never planned or evaluated in their place, so nothing is substituted. The Python API's procedural inserts stay release gaps until item 2.6 and phase3.3 route them through this edit.
- [x] 3.2 Tier 0 API-probe goldens for `SourceSubstance` (set→get readback, booleans as int, `ResolutionOverride` errors, Filter-effect restriction) exact — met (2026-11-08, decision 393 point 4; see §8). The four goldens are admitted in the private store (`source-substance-single-output`, `-booleans-filter`, `-held-property`, `source-resolution-values`); no new recording was needed. Their compared replays passed on f27d4a83, none skipped.
  - Booleans and Filter restriction recorded (2026-10-25): `tier0/api-probes/source-substance-booleans-filter` was recorded under the reference lock (Legacy, recording 5 s, no retry) and admitted (2 private records, store verify available); the inbox copy was deleted after admission. On the fill source's first Togglebutton property, chosen in the reference program so no asset parameter is authored, `set_parameters` accepts 1 and 0 and reads back integers, while True and False raise `TypeError` with the value unchanged; UzPainter already refused booleans with `TypeError`. The admitted single-output capture already shows `get_parameters` returning the Togglebutton as int. On a starter Blur filter source, the `resolution` getter and setter raise `ValueError` 'Resolution property is not available on a FilterEffectNode.' and `active_output` raises `EditionContextException` 'Only valid in single channel context'. r1 and r2 agree. UzPainter now matches these (the getter returned None/UnsupportedProcedural, and active_output raised NotYetSupported). The generator source keeps its refusal because its reference behaviour is unrecorded. Evidence: `tests/python/test_pyapi_effect_sources.py`, 4 passed; `tests/parity/recorder/test_source_substance_control.py` and `test_api_probes.py`, 31 passed after one provenance fix (a `getattr` replaced by the documented `widget_type() -> str`). Still open for exact 3.2: a compared replay of both recordings through the facade, and the four `resolution.value` differences across save/reopen in the single-output capture.
  - Recorded comparisons (2026-10-25): `tests/python/recorded_probe.py` reads an admitted probe's readbacks from the private store and skips with `oracle_unavailable` without it. Both APIs now equal both recordings of `source-substance-booleans-filter` on the filter source's `active_output`, `resolution` getter and setter (type and message, revision unchanged), and on the bool refusal's type and message template for an integer parameter (property name normalised, value and revision unchanged). The native refusal now uses the reference program's text `Bad value for property '<name>': expected value of type <int32> but got <bool>.`; non-integer parameters keep the generic refusal, because they are unrecorded. 6 passed, none skipped, including the fill-source export regression. The four `resolution.value` differences in `source-substance-single-output` are explained by its sequence, not instability: a fresh source reads Auto with value [1024, 1024] (its stored default, equal to UzPainter's `ProceduralResolutionOverride` default), r1 ends by assigning Auto (128, 128), and r2 reopens that same project. A full exact replay of either probe is still blocked by design facts that need a coordinator decision: `resource_id` is UzPainter's own `uzasset://snapshot/...` identity and never the vendor's (clean room), and `get_properties`, `get_preset_list` and `image_inputs` have no recorded metadata.
  - Real compared replay of the six Filter restrictions (2026-10-25, coordinator slice): `test_filter_restrictions_replay_the_recorded_probe_operations` extracts the recorder's own `substance_source`, `substance_read` and `substance_edit` from `painter_probes.py` and executes manifest steps 19-24 of `source-substance-booleans-filter` through the facade. Only the recorded filter node step is resolved to the fixture's filter effect, and `channel_arg` is unused. The steps are the `active_output` getter, the initial `resolution` getter, the Custom setter and getter, and the Auto setter and getter. Each step's type and message equal both private recordings (store API; skipped as `oracle_unavailable` without the store), and again after save/reopen, with revision and filter parameters unchanged. 1 passed. Decision 112 assessment: these are the same public calls on a synthetic fixture with the same observed outcomes. They are compared evidence for the filter error path only, not for the full contracts of `SourceSubstance.resolution`, `active_output` or `FilterEffectNode.get_source`. No trace is recorded and no entry is promoted; any promotion needs a narrower capability context (for example `filter-effect-source`) agreed first. A full boolean replay stays blocked on `first_toggle`, which needs `get_properties` (2.6e).
  - Capture status (2026-10-23 local / 2026-10-24 UTC): the operator confirmed the previous session inactive and authorized lock recovery. The four frozen export controls completed in 118.067 seconds; the separate Legacy SourceSubstance capture completed and was admitted in 32.203 seconds, within its 600-second budget and without retry. Owned reference processes ended and lock release committed (event 1201); the generated collaboration-log view could not refresh because Windows denied replacement, without undoing the release. Source record SHA-256 `127cc7526fd75520cc2983f2d38f4daf704dab1c5c09aaf52767f6d223c85ca6`; environment SHA-256 `456df5534207c3b040e5b330f1c78f3999a5eddd6a30c204e9c0bb053d828ce2`. Admission records observations only: the full compared facade replay and items 2.6/3.2 remain open.
  - Preparation (2026-10-23): `source-substance-single-output` authors 53 operations per recording on the full-UV plane/User0 L32F128, using the exact resource identity observed by the snapshot recorder. Eight getters surround effective parameter/active-output/resolution roundtrips and explicit Custom128/Auto assignments. The recorder waits for shelves initially and after reopen, resolves fresh source handles and preserves exception/type observations without boolean coercion. Readbacks stay private; no asset defaults or metadata are copied into the request. The integrated control and API transport regression run passes 31 tests, plus 49 provenance/dispatch regressions; Ruff/mypy and independent review pass. Capture is a separate, at-most-ten-minute Legacy session after the four frozen export controls, with no automatic retry, ending on identity/setup failure or completed save/reopen. Report elapsed time and every refusal before proposing another probe. This does not cover preset application, image-input edits, multioutput mapping or Filter restrictions, and does not close 2.6/3.2.
  - Observation (2026-10-23 local): each recording has 48 getter observations and five successful setters returning None, with no raised exception. Of 53 source operations, 49 results match across save/reopen; four differ only in `resolution.value` (source operations 8, 17, 26 and 35). The other seven getters remain stable. Counts only: seven scalar parameters (three int, four float), seven properties without internal exceptions, zero presets, zero image inputs and one output. Private structural report SHA-256 `68a548bf47d1c4d38370ae298f2243ee7d8dfedfb3d91d81b3e41d21610bcccb`. No asset defaults or readback values enter the repository, and capture alone supplies no compared UzPainter replay evidence.
  - Capture integration checks (2026-10-23 local): all 298 private-record references for the five new manifests verify. The semantic catalog retains authored requests and passes its generated-content check; 50 recording-request tests and 439 Tier 0/API gate tests pass with no skips. Ruff and mypy pass. The regenerated stability report now covers all 305 current-envelope Tier 0 goldens (166 stable, 139 unstable), replacing the stale 12.1.5 report without rerunning fits. SourceSubstance remains unstable because of its four resolution readbacks; no pending capability is promoted.
- [x] 3.3 Primitive-library tests against independently authored public expectations on the local CPU lane (decision 200); DX12 repeatability (identical bytes across runs)
  - Note (2026-10-19): CPU lane (`primitives`): SqrtRn equals IEEE sqrt on 1.04 M values; both Perlin noises are 0 on the lattice; simplex is 0 at a lattice vertex; the interpolants are checked at their ends and centre; bounds hold; Worley F1 is 0 at a feature point, with F2 >= F1 and the metric order; fBm sums its octaves; an impulse dilates to the structuring element; erosion is the dual of dilation; a blurred impulse is the outer product of the weights. DX12 (`gpu`, 2026-10-19, owner's adapter): 29 probe cases are GPU = CPU bit for bit and repeat byte for byte; tiles equal the whole texture. The probes are authored test formulas, not reference assets.
- [x] 3.4 Reopen test: a project pinning `uzasset://…@<version>` reproduces identical evaluation after save/reopen (RES-04)
  - Note (2026-10-20): the same `admission` case, on the CPU reference lane. The project commits `uzasset://test-generator/ridge@2` with its parameters and curvature input, then is saved, closed and reopened through `ProjectStore`. After reopen it pins the same reference, `CheckPins` resolves it, the request has the same signature and is admitted by the same certified family, and the evaluation is identical bit for bit. A library without that version refuses the pin on reopen. The family is a synthetic test probe. The GPU export path belongs to phase3.3.
- [x] 3.5 Harness self-test: a seeded one-texel residual is reported with exact max/mean/p99 and affected-texel count and is never a pass; a held-out case with a residual fails the asset even when the calibration set is exact
  - Note (2026-10-19): `tests/parity/proc_cert/test_proc_cert_harness.py` runs this self-test on two synthetic families (authored formulas, not reference assets). It covers a one-texel residual reported as max 1, sum 1, mean 1/256, p99 0, 1 affected texel of 256, never a pass, in either set; a memorising fitter that is exact on calibration and fails on held-out; missing blobs; eight held-out access attempts refused; the pin; independence; and spending. These are synthetic evidence only; the item stays open until real families run.
  - Note (2026-10-20): ticked as a self-test of the harness, which is synthetic by nature: the seeded one-texel residual in either set and the memorising fitter's held-out failure are what the item names. Re-run on this branch: `test_a_one_texel_residual_is_reported_exactly_and_never_passes` (both sets) and `test_held_out_residual_fails_the_asset_although_calibration_is_exact` pass. A residual report also passes the repository guard and stays a failure (`test_proc_cert_reports.py`). Certifying real families is the work of the phase3.2 tasks.
- [x] 3.6 Domain-refusal test: a parameter, seed, mesh-map input and resolution just outside the declared domain each raise `UnsupportedProcedural{reason: "outside certified domain"}` before mutation, with nothing clamped or substituted; a project snapshot with that exact signature is still served (decision 222)
  - Note (2026-10-19): `uzp-procedural-tests domain` covers this at the seam. Twenty fields just outside the domain are each refused with the field, the value and the range: a parameter one ulp out, a seed, a mesh-map resolution, format and colour space, an output resolution, and others. No backend plans or evaluates any of them, and a snapshot with the exact signature is still served. The item stays open until the refusal is proven before a document mutation (the revision check), which needs the seam wired into edits.
  - Note (2026-10-20, decision 324 §10): now proven before a document mutation, through `SetEffectProcedural` on a stored project (the `admission` case). Each of these is refused with `outside certified domain` and its field: a parameter one ulp above its range, a seed outside the listed seeds, a mesh-map input of another resolution, an output resolution outside the domain, and an undeclared parameter. The revision stays where it was, no transaction opens, and nothing is clamped or stored. A snapshot holding the exact signature of the out-of-domain request still serves it, and the edit commits it unclamped.

## 4. Acceptance
- [x] 4.1 Acceptance: seam, asset library, facade probes, harness and domain-refusal tests pass; no silent substitution or clamping path exists — met (2026-11-08, §8).

## 5. Tail (docs + tests — check or waive with tailWaiver)
- [x] 5.1 Update or create documentation covering the implementation — `docs/procedural-snapshots.md`, `docs/filter-observations-v2.md`, and `05-procedural-content.md` §7, which now states the implemented scope and the moved methods (decision 393)
- [x] 5.2 Write tests covering the new behavior — the items' tests listed in their notes
- [x] 5.3 Run tests and confirm they pass — §8

## 6. Dedicated H admission protocol (2026-10-26; implementation in progress)

The offline transport component is implemented in
`tools/parity/snapshot_host_transport.py`. It preserves the original receipt
bytes, checks the producer's retained layout and request/context/export joins,
and resolves both recorder pins against one explicit public Git revision with
LF/CRLF variants. Mesh and both export rounds must share one recorded root;
relocating the complete retained directory preserves its identity. Strict JSON
rejects duplicate keys, non-finite numbers and floating-point underflow while
preserving signed zero. Forty affected transport cases passed after review;
the ten unchanged provenance cases remain green from the first run. Type and
lint checks passed. This component neither decodes pixels nor admits evidence,
reads private H, runs the reference program or opens an import route.

`tools/parity/store/snapshot_contract.py` implements the closed structural
policy, artifact, validation-report and admission-document formats below.
Eighty-four authored cases passed, with normal mypy, Ruff and formatting green.
Parsing checks shapes and internal links only; it grants no admission or trust.
`parity/snapshot-producer-policy-v1.json` is policy revision 1, accepting only
the four explicit LF/CRLF pairs of public source revision
`65095c000c9bd5bb3ac8f6b3aa1f0f53ddeef2e8`. Each pair was checked against that
revision's Git blobs. Older producer protocols are not declared equivalent.
Policy revisions are positive exact int64 values; source revisions are full
Git commits. The native validator revision is the embedded protocol literal
`uzpainter/snapshot-capture-validator/1`, separate from code and binary hashes.

`ValidateHostCaptureArtifacts` now validates the six H artifacts without a
destination store or F. It owns the parsed signature/readback, derived /3
metadata and scalar raster, and checks native-precision paired exports. The
signature seed must match the observed integer `$randomseed`, or integer zero
when absent. `VerifyHostCapture` reuses this result and retains its single
authoritative census plus destination UUID/signature/metadata/raster checks.
Seventy-one authored native checks passed in REV371; the static route check
remains green. An earlier duplicated header block failed compilation in REV369
and was corrected after that build ended; its log remains preserved. The
reviewed seed fix intentionally classifies a conflicting receipt seed as
`HOST_CAPTURE_INVALID` at the pure boundary.

`tools/parity/store/snapshot_validator.py` implements the host invocation
contract for the forthcoming test-only native diagnostic. It requires explicit
approved binary/code/policy pins and a policy revision, preserves all six slots,
and verifies fingerprints of the eight actual transport buffers plus the second
receipt read. It checks inputs and executable again before/after invocation.
The snapshot key comes from the pinned native validator's ParamByValue semantics;
it is not confused with the typed hash of the raw receipt signature. Readback
context retains its typed hash. Ninety-three affected Python cases passed,
including transient input changes and integral-double/signed-zero signatures.
Subprocess execution in these tests is authored/mocked. The diagnostic command,
real H validation and store publication are still separate dependencies.

This is a technical implementation contract, not an implemented importer, an admission of any private H, or completion of 2.6j. It extends private artifact transport for decision 363; the stored Filter V2 schemas and the snapshot /1-/3 schemas do not change. No private H or old steps 16-18 were read to prepare it.

### Existing trust boundary

`tools/parity/recorder/output.py::write_run` validates the golden record, build/manifest join, blob hashes and complete blob references, copies the files, and writes `READY` last. `tools/parity/store/manifest.py::record_run` checks `READY`, schemas, reference hashes/sizes and closure before storing the run. Neither mechanism independently authenticates that the reference program executed the operations: `READY` is a completion marker, not an execution attestation. `OracleStore.resolve/load` verify bytes, and the low-level `add_record` accepts a kind string; neither is a semantic H admission authority.

H's actual producer is `python/uzpainter_snapshot/bridge.py` with `painter_side.py`, invoked by `src/procedural/snapshot_cli.cpp`. It writes the original `request.json`, `capture.json` (`uzpainter/procedural-capture/1`) and two scalar/two RGB EXRs. The receipt includes source/readback/signature data, export results and file hashes, and the two recorder source hashes. The bridge checks final readback stability during execution, but the receipt does not contain an independently authenticated execution transcript. Its source hashes identify claimed producer code; they do not prove that this code ran or that arbitrary submitted pixels came from the reference program.

The proposed admission retains the existing owner's local-ingestion trust boundary. It validates the submitted bundle and records its limitations explicitly; it does not demand an unavailable historical signature or manufacture one. Existing operational capture history may support a coordinator's provenance assessment, but a caller boolean, a matching code hash or `READY` alone is never described as proof of real capture. No authenticity assertion is added to the receipt. Synthetic tests establish validator behavior only, not provenance of a real H.

### Closed private admission document

Proposed schema literal: `uzpainter/parity/snapshot-capture-admission/1`. Exact root members: `schema`, `protocol`, `capture_id`, `producer_policy`, `artifacts`, `provenance`, `validation`, `admitted_at`. Unknown fields refuse. Protocol is exactly `paired-scalar-rgb`.

- `artifacts` has exactly `receipt`, `request`, `environment`, `environment_binding`, `scalar_exports`, `rgb_exports`. Each non-null reference has exactly `record_id`, `kind`, `sha256`, `size_bytes`. Hashes are lowercase SHA-256; sizes are exact nonnegative int64, never booleans or floats.
- `receipt` is record ID `receipt`, kind `snapshot_receipt`; `request` is ID `request`, kind `snapshot_request`. `scalar_exports` is exactly two references, IDs `r1-scalar`, `r2-scalar`, kind `snapshot_scalar_export`; `rgb_exports` is exactly two references, IDs `r1-rgb`, `r2-rgb`, kind `snapshot_rgb_export`. Array position and ID together fix round identity. Equal bytes may share a blob hash without merging the four semantic slots.
- In this initial protocol, `environment` and `environment_binding` are both null. Names `snapshot_environment` and `snapshot_environment_binding` are reserved but not accepted. The current producer has no supported H environment/binding representation, and current native `VerifyHostCapture` likewise requires null/null. Do not derive these from F, current machine state or an invented capture-time envelope. Supporting them later requires a closed representation and validation rule, not a generic kind switch.
- `capture_id` is the typed canonical SHA-256 of exactly `{protocol, artifacts}`. This binds the request, all roles and round order; private paths are not identity. The original receipt bytes remain immutable, including their historical project UUID/revision and producer identity.
- `producer_policy` has exactly `revision`, `sha256`: the explicit reviewed allowlist revision and the hash of its complete file. The allowlist is a separately supplied, coordinator-pinned repository input, never selected by the receipt or fetched by its hash. Its closed records enumerate protocol plus exact accepted `(bridge_sha256, painter_side_sha256)` pairs and their reviewed repository revisions. Independently accepted hashes cannot be mixed into an unreviewed pair. An unknown producer pair or mismatched allowlist revision/hash refuses.
  The proposed allowlist itself has exactly `schema`, `revision`, `producers`, with schema `uzpainter/parity/snapshot-producer-policy/1`; each producer row has exactly `protocol`, `source_revision`, `bridge_sha256`, `painter_side_sha256`. Revision identifies an immutable reviewed policy; duplicate rows and unknown members refuse. Policy path/revision/hash are explicit trusted coordinator inputs, not fields a submitted capture can use to grant itself permission.
- `provenance` has exactly `basis`, `execution_attestation`. Values are fixed by this admission version to `owner_local_submission` and `none`, respectively, not caller options. This states the trust boundary honestly; it is not a synthetic bypass flag or a claim that producer hashes authenticate execution. A future attested producer needs an explicitly versioned protocol.
- `validation` has exactly `validator_revision`, `validator_code_sha256`, `validator_binary_sha256`, `signature_sha256`, `capture_context_sha256`, `scalar_raster_sha256`. These are computed by the actual validator invocation from reviewed validator code/binary and decoded submitted artifacts, never accepted as supplied proof. The capture-context hash covers the validated complete original H readback with typed canonical JSON. This is H artifact validation, not the later frozen-host native proof.
- `admitted_at` is the first successful local admission's UTC timestamp. It is not a claimed capture timestamp, is excluded from `capture_id`, and is retained unchanged on an idempotent retry.

### Dedicated entry point, identity and publication

Add a dedicated `admit-snapshot-capture` command accepting explicit receipt/request/export paths and explicit producer-policy revision/hash. It does not execute the reference program. Do not add `snapshot_*` to `golden-public.json`'s general kind enum or to generic `record --kind` choices. Generic `record_file`, `record_run` and low-level `add_record` must refuse reserved `snapshot_*` kinds before writing anything, including when called directly. The dedicated route validates the whole bundle; no individual EXR can acquire H admission by a kind label.

Reuse content-addressed private blobs, but publish one closed admission document in a dedicated private namespace, proposed `snapshot-captures/<capture_id>/<producer-policy-sha256>.json`. Its role references are the authoritative membership entries; do not invent a golden ID, golden recipe or missing reference build ID to fit the existing corpus layout. This avoids changing `StoredRecord` and keeps H separate from F's admitted golden record. A small `OracleStore` resolver for this namespace must validate its schema and IDs, enforce the pinned producer policy, and rehash every referenced blob. General store integrity checks must include these documents and references.

Validate all shapes, source relationships, native exports and conflicts before publication. Rehash during copying. Publish the complete admission document last through a race-safe write-once operation; do not overwrite a competing entry. Interrupted writes may leave unreferenced content-addressed blobs, but without the final valid admission document they authorize nothing. Retry can reuse verified blobs and finish publication. No automatic deletion or recovery is part of this proposal.

The idempotency key is `(capture_id, producer-policy-sha256)`. An existing entry must match the semantic artifact roles/bytes and policy exactly and still resolve; then return that immutable entry, including its original validation identity and timestamp. A different policy is a separate explicit revalidation, never an implicit upgrade. Conflicts include kind, record ID, role, size and hash, not hash alone; current `refuse_conflict`'s hash-only check is not sufficient for this route. A malformed or partially published admission remains unavailable and cannot be silently overwritten.

### Validation and consumer split

Python orchestrates closed parsing, policy selection, path containment, artifact hashing, publication and lookup. Reuse `capture_request`/`validate_readback` semantics without importing any reference runtime into the host process. Preserve integer/double distinctions and signed zero; no caller-provided normalized parameters. Check the receipt's exact schema and export topology, the versioned request/resource relation, source identity, effective scalar parameters, recorded projection/channel/tree domain and fixed four file names/round slots.

Native code should extract a pure artifact validator from the existing `CheckReceiptProtocol`, `CheckReadback`, `RequestFromSignature`, `ReceiptSourceMetadata` and `SnapshotExportTexels` logic. It decodes native precision, validates the complete /3 observations and signature relation, checks scalar repeat equality and every RGB component bitwise, and returns hashes bound to this invocation's artifact bytes. Do not substitute image-library conversions or caller evidence JSON. This extraction must preserve the existing original-protocol rules; it does not retroactively require an effective-settings getter absent from H's protocol.

Proposed native seam: `ValidateHostCaptureArtifacts(receipt_bytes, request_bytes, scalar_exports[2], rgb_exports[2]) -> expected<ValidatedHostArtifacts, ImportRefusal>`. Inputs are actual bytes, not a destination `ProjectStore`, accepted-count flags or an injected validation result. The private result owns the parsed signature, derived /3 metadata and validated original readback plus decoded scalar bits, so the existing `VerifyHostCapture` can consume the same result before performing its unchanged destination checks. Producer-policy selection and local-origin assessment remain host-side; native parsing must still validate the receipt's recorder-hash field shapes. Source data and typed values are never reconstructed from the report's digests.

A diagnostic `snapshot-capture-validate` mode may invoke this seam without any F, project mutation, store admission or the reference program. Its private input transport has fixed six role/round slots pointing to files; the mode computes their hashes and sizes from opened bytes. Its success report has exactly `schema`, `protocol`, `artifacts`, `producer`, `signature_sha256`, `metadata_sha256`, `capture_context_sha256`, `scalar_raster_sha256`, `validator`. Proposed schema: `uzpainter/parity/snapshot-capture-validation/1`; `artifacts` uses the admission roles/IDs with computed references and null/null environment fields. `producer` has exactly the receipt's `bridge_sha256`, `painter_side_sha256`; it is a claimed code identity pending policy matching, not an execution attestation. `validator` has exactly `revision`, `code_sha256`, `binary_sha256`. `ValidatedHostArtifacts` and report construction are internal results; no API accepts this report as substitute input to the native validator.

The validator computes its code hash from build-embedded validator source and its binary hash from the running executable, following the existing frozen-proof identification pattern. Its revision is tied to that reviewed build, not read from the caller's environment or current worktree. The Python command launches only the coordinator-selected reviewed validator binary, checks the actual executable hash against the explicit approved build pin before and after invocation, and joins the returned code/binary identities and every artifact reference to its independently hashed input bundle. It captures the report privately, requires successful exit plus the exact closed schema, and refuses missing/truncated output, mismatched identities or changed inputs. A self-reported hash alone is insufficient; a caller-supplied success report cannot admit H. These checks identify the validator that ran and the bytes validated, not the historical execution of the reference program. This is a diagnostic validation route only, not a real V2/F import command.

`VerifyHostCapture` remains responsible for the later destination-specific checks: project UUID, selected snapshot/signature, /3 metadata and authoritative census raster. The dedicated admitted-H loader supplies bytes only for roles/hashes present in a fully validated admission document. It does not turn `ArtifactBytes` into an arbitrary hash-to-file map or treat `store.load(hash)` as admission. F's `admitted_record`/envelope path remains separate. H admission alone authorizes no V2 entry insertion, Filter evaluation, capability promotion or comparison against old expected values.

### Small implementation and test slices

1. Add the closed schema and pure host-side validator in a new `tools/parity/store/snapshot_capture.py`, with a focused test module; wire only the dedicated command and resolver. Keep existing golden schemas/commands unchanged apart from early reserved-kind refusal. Extend `OracleStore.check` for the dedicated admission namespace. Update `parity/STORE.md` only after the contract is accepted.
2. Extract the native pure artifact validator with authored EXRs and receipt/request fixtures; share it with `VerifyHostCapture`. No native build or implementation is authorized by this note itself.
3. Test unknown/missing fields, bool-as-int, malformed hashes, unreviewed producer pairs, policy revision/hash mismatch, missing roles, swapped rounds, duplicate IDs, legitimate repeated blob hashes, request/receipt/source mismatch, changed numeric types and signed zero, wrong EXR precision/dimensions, RGB-component/repeat differences and unavailable environment claims.
4. Test direct generic-kind refusal before any store write; hash-correct blobs with no admission stay unavailable; same hash with wrong role/kind refuses; mutation during copy refuses; interruption before final publication grants no admission; retry preserves the original document; concurrent conflicting publication refuses; corrupt/missing admitted blobs become unavailable. Keep existing golden `record/fetch/verify` regressions green.

Transport and structural parsing are complete software components. Native artifact validation, trusted diagnostic execution and authoritative publication remain separate implementation dependencies; all real H/F acceptance gates remain in force.

### Storage and command implementation (2026-10-26)

The dedicated `admit-snapshot-capture` command now always invokes the trusted
validator, including retries, then publishes the complete immutable admission
last. Resolution requires explicit approved policy pins and exact role/round
membership, with fresh hashes of every blob. Public policies remain outside the
private blob index. Generic admission paths refuse `snapshot_*` before writes.
No-overwrite publication preserves competing or interrupted staging files; an
OS lock serializes the entire shared blob-index update. Matching retries return
the original document, timestamp and validator identity after fresh validation.

Forty-six affected tests passed, including the corrected multiprocessing harness
retry; mypy, Ruff, formatting, independent review and the repository guard passed
on the frozen files. This tests storage with authored data and mocked validator
invocations. The real native CLI-to-wrapper-to-store integration remains pending;
no private H was read or admitted, and H/F acceptance remains open.

### Native diagnostic and real authored integration (2026-10-26)

The test executable now provides `snapshot-capture-validate --input-stdin`:
closed UTF-8 input up to 64 KiB, six absolute regular-file slots, exact owned
buffers and the pure host-artifact validator. Success emits one closed report;
refusals emit only a reason code. Its source identity frames eight build-embedded
files without EOL normalization; its executable identity hashes the full running
binary. Complete sized reads reject short reads and check errors after EOF probing.

REV376 completed 25 diagnostic/integration nodes plus the existing 71-check V2
regression. Real Python command-to-wrapper-to-native-to-store tests passed for
authored values 0.5, 1.0 and -0.0: complete membership, native signature identity,
immutable retries and corrupt-blob unavailability. The first run found Windows
stderr CRLF translation and a missing fixture parent directory; both root causes
were fixed after compilation ended, then only the 22 failing nodes reran. The
four unaffected passing nodes retain their evidence. All 26 distinct nodes passed.

Root verified six frozen source hashes, six preserved logs, the retained binary
and an independent reconstruction of the framed code hash. Binary SHA-256:
`84039830ec80f399ea10d52b6cf53386d34b3488aa167aa039c5d4b7023eb88e`;
validator code SHA-256:
`72aaa453a3f636ffd34420c489780cfd0835258d9b5d547f62c5c19ba7b943e5`.
Logs: `tmp/scratch/rev376-native-tests.log` and
`tmp/scratch/rev376-native-tests2.log`, with their JUnit XML and build logs.
Static checks, independent review and guard checks passed. This completes the
authored integration dependency only; no private H was admitted or V2/F import
enabled, and real H/F acceptance remains open.

REV379 validated and admitted the retained original /3 toggle-zero H recording
through that pinned native diagnostic and the dedicated private store route.
Before publication, its original receipt hash matched capture history, its
producer pair matched policy revision 1, its source matched A's public resource
query, and the actual native signature matched the historical native key. The
raw typed signature hash was not substituted for that key. Fresh admission then
validated again, published all six role/round slots and resolved complete
membership successfully. Private audit SHA-256:
`0890d8fbd69ab4b48e058c812bfa6ef60b8fa297b289d903888e441f4e26ef51`.
The original recording remains unchanged; provenance stays owner-local submission
without historical execution attestation. This accepts H artifact admission only.
F effective settings, independent context capture, destination relation and the
frozen-host proof remain open before any real V2 import.

The exact step 5 `resource_url` of the pinned recipe A
(`source_substance_control.booleans_filter_request`, not the V1 control) was also
checked against the original H request, receipt and observed source URL: all
three match. This does not substitute for the future fresh F pre16 source-state
and destination joins.

## 7. Read-only F context software (2026-10-26)

The separate `filter_context_contract`, recorder `filter_context` and
`painter_filter_context` modules collect documented getter leaves and validate a
closed five-boundary context sequence: after create, after setup6, pre16 in both
rounds, and after reopen. They preserve actual serializers, exceptions, integer
and double types, signed zero, node/parent UIDs and fresh source resolution.
The original A recipe stays unchanged. No runner hook or real capture is enabled
by these modules alone.

The contract validates the complete observable census, role lookup joins,
host/Filter UID continuity, original Paint identity/name, neutral geometry,
host blending, Filter channels and per-channel values. Channel formats, depths
and flags use documented types without inferring the Color flag. UV symmetry
refusals remain explicit observations. Missing tangent space, workflow and mesh
unit scale always refuse with `F_EFFECTIVE_SETTINGS_UNVERIFIED`; callers cannot
turn omitted evidence into defaults or override the gap.

Seventy distinct focused authored tests passed (69 before the final provenance
case, plus that case; affected exception cases were rerun after the helper fix).
Mypy, Ruff, formatting, independent review and guard checks passed. The new
provenance test binds every allowed getter to the documented symbol catalog and
rejects arbitrary dynamic dispatch. Two existing documented symbols were added
to that catalog with their exact Sphinx anchors; the 12.1/Python 0.3.5 edition was
confirmed against existing capability provenance and the installed inventory.
The complete 37-node recorder provenance suite passed across the initial run and
its single affected retry. No guard was relaxed or capability promoted.

### Desktop navigation preflight (2026-10-26)

The Project Configuration survey now checks the input desktop read-only before
focusing the reference program or invoking UI navigation, and rechecks before each action,
including Cancel. Unavailable or non-Default input desktops, missing foreground
identity, PID zero and LockApp refuse navigation. Desktop handles are closed on
every path; private diagnostics use fixed reasons without arbitrary desktop
names or exception text. Existing owned-window and hit-test checks remain active;
API-only captures do not use this UI preflight.

All 66 affected authored tests passed: 44 in the initial run and the 22 whose
default pytest temporary directory was inaccessible in the sandbox in a scoped
escalated rerun, with the configured external tmp_path and no basetemp override.
The final rerun log is `tmp/scratch/rev383-desktop-permitted-tests.log`.
Mypy, Ruff, formatting and independent source review passed. No actual desktop
navigation or the reference program run was performed for this change. The check observes a
point in time; existing per-action ownership guards still apply.

### Owned F context runner (2026-10-26)

The dedicated runner records the unchanged recipe A with the five context
boundaries, through the existing owned-process lock, transport and cleanup. Its
distinct authored request is `tier0/api-probes/filter-context-a`. Default probe
hooks and Raw capture policies retain their prior behavior. The recorder digest
now includes the injected F contract, retaining its existing 64-bit,
LF-normalized provenance format rather than claiming execution attestation.

The F trace is reconstructed from ordered recorded outputs. Lifecycle evidence
uses documented state getters actually called after create/save/close/open;
helper aggregates and the short-circuited closed-state edition check are not
presented as getter outcomes. Extra outputs, identity readbacks and reopen
resolution have closed producer shapes. Lifecycle phases must be contiguous
and ordered. Rebind by the original location is required for this F domain;
the producer's UID fallback remains a refusal here.

Completion checks require exactly r1/same_session and r2/after_save_reopen, the
recipe key, the authored public manifest and matching private receipt bytes.
They do not grant F domain or effective-settings acceptance. Reconstruction
checks the observable F domain separately; missing effective settings continue
to refuse. No real F run has occurred at this checkpoint.

The 157 original affected cases, twelve additional closed-trace cases and eight
completion cases passed across focused runs and affected retries. Failed authored
test assumptions were corrected without repeating unaffected passing suites.
Logs are `tmp/scratch/rev382-tests.log`, `tmp/scratch/rev383b-tests.log`,
`tmp/scratch/rev384-tests.log` and `tmp/scratch/rev384b-tests.log`, with the
earlier focused retry logs preserved. Static checks and independent review passed.

REV385 then captured the actual F request through the committed runner
`1b6bfc63`: two rounds, 317/260 context leaves and two private references admitted
and freshly verified in the store. The owned reference program stopped, its lock released,
and independent checks found no reference program or endpoint. All 35 frozen producer
source hashes remained unchanged; the recorded version was
`uzp-recorder/1+src.6fdbba920f54307b`. Capture report SHA-256:
`34091ee1a9d5af10c3d8dcfed20efd8437e6ed6280a773b3091a7086b27c3e3d`;
source-freeze audit SHA-256:
`5e51036235ee8ff5dd21ca5d8e48584cde971b7913aa85c1a459612be684aa94`.

The committed reconstruction validated the actual five-boundary observable
context, while `require_effective_settings` refused the missing effective
settings. Private context audit SHA-256:
`fe5e79044c3b07b858bad3702e8cb61326431d14d8c9c93056a23a829ba04f4a`.
The public manifest hashes to
`633e37df7f48566569597dc555ae8e40db4992e46c3e1d7f146e4800d5ee3674`.
This does not establish F/H source-state equality, the destination relation,
effective project settings or the frozen-host proof, and does not enable import.

### Offline F admission and context validation

`filter_context_validation` revalidates the public request, exactly two admitted
private references, stored bytes, schemas, Legacy environment, recipe/input pins
and recording identities before reconstructing the observable context. It checks
registry bytes and the selected envelope before and after validation, including
domain refusals. Receipt integrity and source provenance are not runtime or PID
attestation. Private reports preserve receipt and domain results separately;
missing effective settings always leave acceptance blocked, with no override.

Twenty-nine distinct authored cases passed: 27 initially, then two new registry
drift cases and two affected cases after review. Mypy, Ruff, formatting and final
independent review passed. Reports are write-once outside the repository, and
stdout carries hashes and counts only. The command exits 2 while acceptance is
blocked even when receipt and observable-domain validation pass. No actual record
has yet been processed by this new command at this method checkpoint.

After commit `59098434`, the first real validation correctly refused the missing
authored plane input in the store; its report remains unchanged. The public
371-byte `plane.obj` was then admitted through the normal input command after
checking its existing authored hash. The next validation passed both receipt
and observable domain: two rounds, five boundaries, 577 context leaves and zero
diagnostic failures. Effective settings and importer acceptance remain blocked.
Private successful report SHA-256:
`09394a9f839b9ac71552382f009785de55304b9c2222340a4a139008c6e14aef`;
preserved initial refusal:
`0eaeb370da68594d6547837da599a775a0385f13fab9dd03849fb78995fea135`.

### Admitted F/H source-binding diagnostic

`filter_source_binding` checks J1-J4 using actual admitted F and H bytes, never
caller-extracted values or success flags. F receipt/environment and observable
context validation precede complete identity, typed pre16 parameter equality,
integer-write and boolean-probe state continuity and output/input/active-output/resolution
joins. The public H and F serializers have an explicit resolution projection;
F tuple/list container kinds remain in the diagnostic, while unrepresented
containers refuse. Numeric types and signed zero remain distinct.

The registry is rechecked on success and every refusal; drift supersedes the
result while preserving only a sanitized prior reason code. I/O failures expose
no paths or observed values. Twenty-three authored cases, static checks and
independent review passed. The result is diagnostic only: it cannot construct
VerifiedFilterContext, authorize import or establish the destination relation.
No real F/H binding has been attempted at this method checkpoint.

The first real binding under `5f8d88b3` refused `J3_PRE16_STATE`; its immutable
report hashes to
`3061ab9a1198907cfbac49396fb01625e0c3c9a839e7c28b29786b7b798bf8c2`.
Review found the method's requirement that step 14 succeed contradicted the
existing public contract: recipe A deliberately probes boolean acceptance, and
probe refusals are observations. Both real rounds kept the integer-zero state
after a TypeError from the boolean probe. The corrected method requires step 12
to succeed, steps 13/15/pre16 to read the same typed map, and step 14 to succeed
or record TypeError. Other errors and changed state refuse. The outcome remains
explicit in the diagnostic without messages or parameter values. All 27 authored
binding cases passed, including refusal, partial-state and failed-integer-write
cases; independent review and static checks passed. No importer requirement was
waived.

The F producer is now selected by a single immutable, reviewed profile outside
the recorder: `uzp-recorder/1+src.6fdbba920f54307b`, source revision
`1b6bfc63332c4d38111fe830ecdcb77fe331f78d`. Validation no longer equates a historical
capture's producer with the current working tree. Unknown or future producers
still refuse; no caller-supplied policy or trust flag is accepted. The report
explicitly retains the 64-bit/LF-normalized provenance limitation, without
runtime attestation. All existing receipt, envelope, registry and domain checks
remain, and effective settings still block acceptance. Thirty-three validation
tests passed; binding fixtures explicitly name the reviewed historical producer.

After the corrected method/profile commit `3b66031d`, the real admitted F385 and
H379 pair passed J1-J4. Both boolean probes remain recorded as TypeError refusals;
their observed typed state stays unchanged and matches H. Private diagnostic
SHA-256:
`6913181e7760c933abb6ec098f40e7ddc92836ee2bd8d0a48405fbc61fa2c505`.
The earlier refused attempt remains preserved. This establishes the diagnostic
source binding only; effective settings, destination binding and the frozen-host
proof still block any real importer authorization.

### Historical V1 host binding validation

The completed, scoped Grok and Kimi reviews of decision 362 / slice 2.6g
identified one confirmed V1 gap: an entry without a current filter binding
escaped the host-link checks. Every entry now requires an existing host binding
with the same channel and descriptor. Historical entries remain valid without
live nodes or a consuming filter binding; V2 is unchanged.

The frozen native change passed the store build and both affected V1 and V2
cases. Authored tests cover missing hosts, mismatched channels and descriptors,
and canonical preservation of a valid historical entry through save/reopen.
Independent review and source/log hash checks passed. Evidence:
`tmp/scratch/rev391-store-tests.xml` (two passed, no failures or skips). This
fix does not close the outstanding settings, destination or frozen-host proofs.

### Physical-size selector survey extension

The private Project Configuration survey has an opt-in `--physical-size` mode,
requiring `--configuration`. It preserves the initial observations, reads already
visible section content, or expands the uniquely identified owned title once.
The Cancel control is discovered before expansion and revalidated on exit.
The default artifacts and positional request arguments are unchanged.

Mypy, Ruff and independent static review passed. The 84-case survey suite and
four additional section/content refusal cases passed. These are authored tests;
the next owned survey will observe actual selectors. Neither this extension nor
a separate survey project establishes effective settings of the historical F.

The owned REV393 survey completed, expanded the section once, cancelled, and
stopped its reference process. Independent checks found no reference program, no endpoint,
a free lock and all 35 frozen producer sources unchanged. Private section JSON
SHA-256: `a7c99f9290925faaea68194bbe528740fb0d714df4a90694fc72e1c14f21baaf`;
screenshot: `52121e83e5892b8fd5a671b21420e12e1ca219280c4b542422211d770729b413`.
The selected internal-unit mode establishes a usable selector, not F settings.

Two independent public-source reviews support the closed future derivation
`unitless-obj-internal-centimetres-v1`: an authenticated unitless OBJ actually
imported, bound internal-mode observations and a complete unchanged import/scale
trace establish one centimetre per OBJ unit. The new subsection in
`docs/filter-observations-v2.md` keeps that derivation distinct from a numeric
getter, requires all five F boundaries, and forbids retrofitting historical F.

The private schema now transports UI JSON as `settings_panel_readback`, distinct
from API results and operator-entered settings. Screenshots use the existing
`settings_panel_evidence` kind. This transport grants no acceptance. Mypy, Ruff
and independent review passed; 97 schema cases passed (96 initially, then the
single sandbox-blocked standard `tmp_path` case with normal external access).

The survey now accepts a structural evidence sink and an opt-in `bind_identity`
flag for reuse by the owned F session. Bound snapshots preserve each control's
actual visibility and process ID, plus the dialog's HWND and process ID. The
default payload and navigation actions are unchanged. Thirty-seven affected
authored cases, Mypy, Ruff and independent review passed. This supplies the
collector interface only; no new F capture or settings admission has run.

The pure settings contract now validates exactly five adjacent panel/image
triples, preserving the recording identity and all other operations for the
complete F trace parser. It checks typed context hashes and reread bytes,
process/session/project/window bindings, unique owned controls, exact imported
plane bytes and the documented unitless-OBJ derivation. Raw observations remain
separate from derived settings. Its result is not an admission or a native
`VerifiedFilterContext`; the caller must validate the full trace and admitted
artifacts first. Sixty-three authored contract cases and independent review pass.

Shared receipt checks retain admission-before-read, hashes, environment, input
and round validation. The historical public wrapper still requires its exact
manifest, two references, golden and immutable producer. Sixty validation/binding
regressions pass after the extraction. The recorder digest now includes the
settings contract; three source-change/LF-normalization tests pass. Mypy and
Ruff pass. A separately pinned settings producer and actual bound F capture are
still pending; no historical setting has been inferred or promoted.

The owned settings collector and the new `filter-context-settings-a` runner now
record one UI panel and two private PNGs immediately after each context boundary.
Mesh hashes bracket the actual creation, and the collector rereads the full
context after Cancel. PID/ownership checks bracket each image before writing;
the run directory must be private, existing and fenced, and images are write-once.
The helper requires the session's own claimed creation UUID. Historical mode
does not perform the new input reads, and its parser remains closed.

The authored integration traverses the real runner, collector, survey, UI tree
serialization, settings extraction, full context parser and derivation; a
non-target unit selection refuses. Nineteen collector and 48 runner cases pass,
including image ownership changes and the historical no-new-I/O case. One test
initially looked for screenshots in the inbox instead of the private work run;
the corrected assertion passed, and the original failure log is preserved.
Mypy, Ruff, independent final review and five source plus three log hash checks
passed. No real settings capture has run at this checkpoint.

The settings producer is explicitly pinned to source revision
`7c3f819cf420a1b9369882893f0950036186a491`, version
`uzp-recorder/1+src.89f3bbffae21361e`. Root and independent review recomputed all
37 source inputs from Git; the historical producer and resolver remain separate.
Unknown or future producers refuse. The public settings request contains no
private references before capture.

The new offline loader validates exactly twelve admitted references (record,
environment and ten PNG roles), full trace/context, original imported mesh bytes,
UI bindings and the documented derivation. Manifest references are unordered;
record slots remain strictly ordered. Registry checks run on success and refusal;
errors are value-free and reports write-once. Thirty-one authored loader cases
pass after rerunning a sandbox-blocked standard `tmp_path` invocation with access.

Source binding selects only the historical or settings golden through its fixed
loader, then runs the unchanged J1-J4 joins. The settings result retains its
derivation and the hash of original authored settings, while destination binding,
native proof and the native F gate remain outstanding. Twenty-seven historical
and ten new binding cases pass. Mypy, Ruff, independent review and frozen source
checks pass. These are software checks; actual F settings capture is next.

REV398 captured the new settings golden through the pinned producer. The owned
reference program stopped; independent checks found no reference program, no endpoint and a free
lock. All 37 producer source paths and byte hashes remained unchanged. Capture
report SHA-256:
`ff36d28702a6492801801276c2226b5ec38ebf8ae3dd125992a94be97423ab86`.

REV399 admitted its twelve private references and validated the admitted bytes:
two rounds, five context boundaries, ten decoded screenshots and zero diagnostic
failures. Effective settings derive through the documented bound protocol.
Validation report SHA-256:
`b158787b23371722c6ef51ac800c037d95c7c207f303bea06bb4a37608acaaeb`.
The public manifest hashes to
`75697dd6f29574c2a214831b728f8879c9b86f25f1d93e7ceeaaad566207db31`.

The fresh admitted F and original admitted H379 then passed J1-J4 through the
permanent source-binding API. Original H admission and prior binding report
hashes were checked before reusing their approved capture and policy pins.
Private binding diagnostic SHA-256:
`f54937adb0761c95bead1ee4c554ca7e424b0d34fc12ceb8d81b8b77a7270bdc`.
Historical F385 and its reports remain unchanged. These checks establish the
bound settings and diagnostic source relation only: destination mapping, native
F validation and frozen-host proof remain required before real import.

The native transaction now requires a private target seal: owning store instance,
base revision and projection, prospective projection, role mapping, inventory and
H/F identities. The store-instance binding is transient and never serialized.
State-dependent checks remain inside `Submit`, preserving exact same-request
replay before revision checks. A token from a clone with the same UUID, revision
and projection refuses; divergent seals leave no mutation or operation record.
No production F factory or runtime entry point was added.

REV400 passed both focused Python nodes and all 81 native authored checks through
one fixture build. Mypy, Ruff, independent review and frozen source checks passed;
the retained H379 validator binary remained unchanged. Logs:
`tmp/scratch/rev400-seal.log` and `tmp/scratch/rev400-seal.xml`.
This closes the transaction-seal defect only; native admission, full F validation,
destination construction and the real frozen-host proof remain open.

### Native F admission, settings and trace

The C1 reader validates the fixed request and producer, the current compiled
envelope, all twelve authoritative store entries before any private blob read,
and every referenced byte hash and size. Windows handle fences reject reparse
paths. Registry bytes are checked before and after success or refusal. Its
private result proves admission integrity, not reference execution attestation.

C2 preserves the original record identity while validating the five bound panel
triples, UI/process/project bindings, mesh evidence and complete bounded PNG
decoding. C3 reconstructs the full ordered trace and five context frames, validates
the complete census and computes the four per-round hashes without dropping
observations. Effective settings are derived only after the C3 token joins the
same admitted record. No caller flag, Python report or mutable result grants a
native `VerifiedFilterContext`.

The focused union passed 88 admission checks, 60 settings checks, 50 differential
trace scenarios plus one cross-capture identity check, and the existing 81 seal
checks. Mypy, Ruff, Zig formatting, independent reviews, the public-data guard
and frozen source checks passed. The retained H379 validator binary was unchanged.

The initial integrated build exposed a local exception-name collision; its log
is preserved in `tmp/scratch/rev403-gates.log`. Removing redundant local fixture
imports also restored a single shared native build across the selected wrappers.
The next run passed admission and seal; two authored expectations needed
correction: Pillow accepts some incomplete PNG framing/raster data, and UUID
drift is correctly rejected by the panel gate before the trace gate. Native
validation was not weakened. Both remaining nodes then passed, including all
fifty differential scenarios, with one fixture setup per run. Evidence remains
in `tmp/scratch/rev403b-gates.log`, `tmp/scratch/rev403c-gates.log` and their JUnit
XML files. No unaffected passing node was repeated solely for these corrections.

These are authored native checks. The real destination mapping, H admission
gate, production factory/command and frozen-host proof remain required before
actual import. No real native F import, full-suite acceptance or task closure is
claimed by this checkpoint.

### Native destination, H admission and real command

C4 now checks the complete starting shape and J1-J4, constructs the destination
without touching the store, preserves retained data, and rejects unknown nested
projection/blending state. Only the exact approved inactive constructor defaults
may be removed. Missing host, Paint and Filter ids follow one deterministic order.
H admission reads the closed snapshot admission and fixed compiled producer policy
before any blob, validates all six artifacts natively and rechecks both documents.

The real C5 entry requires admitted H, the strictly parsed request and the C4
result. Its private seal binds the actual store, revision, base, evidence,
prospective projection and allocated ids. Mapping, allocation, frozen-host proof
and observation insertion occur inside one Submit. C6 registers the production
command, checks retained replay before mapping under the project lock, saves only
after commit, then reopens and verifies ObservedFilter. Legacy transaction tests
and same-token replay remain covered.

The focused union passed 328 authored native checks: admission 88, destination 61,
H admission 25, payload 46, transaction 97 and command 11. The command tests cover
one revision/operation, original UUID preservation, getters after reopen, retained
replay after later edits, and byte-identical refusals for stale/horizon/corrupt
operation rows, invalid starting state and failed native proof. Their F envelope
uses the existing private test friend with authored pins because the compiled
private machine envelope has no authored preimage. H retains its compiled policy.
The public command always uses compiled F pins; synthetic results do not certify
the real reference program import.

The test-friend production guard and two public UzPainter.exe command smoke tests
also passed, for nine Python nodes across focused runs. Mypy, Ruff, Zig formatting
and independent reviews passed. The initial build log records the fixed local
Refuse name collision; the only subsequent failure was a Windows MAX_PATH fixture
path, corrected by shortening only the test folder name. Passing cases were not
repeated for that fixture correction. Logs remain in
`tmp/scratch/rev405-gates.log`, `tmp/scratch/rev405b-gates.log` and
`tmp/scratch/rev405c-host-app.log`, with JUnit XML beside them. All 40 final frozen
source hashes and the retained H379 validator binary remained unchanged.

The real import on the original H store, its production-pin validation and proof,
and the remaining task acceptance obligations are still pending at this software
checkpoint. No full-suite result, push, PR, archive or reference parity is claimed.

### Independent replay preparation and inactive-channel coverage

The authored destination coverage now includes an observed inactive Filter channel,
a consistently raised one, mixed mode/opacity outcomes, cross-round disagreement,
and a raised inactive host blending leaf. All 66 destination checks passed; the
focused native union is now 333 checks. These fixtures use the existing fake
recorder and rebound authored settings panels, never private observations.

The V2 facade replay helper and its private configured test are implemented.
Preparation checks the saved import operation, selected V2 entry and file hash
through read-only SQLite; these are structural checks, not a new native proof.
The worker then obtains six traced native getter results across close/reopen,
checks three getters on a stale source handle and verifies that the original file stayed unchanged.
Only successful native collection permits comparison with admitted F and then
the independent older recordings. Comparisons preserve integer/double distinctions
and signed zero. No Save, project copy or capability promotion is performed.

Thirty pure replay tests and two public application smoke tests passed alongside
the 66 native destination checks: 33 pytest nodes in 33.95 seconds, with sequential
native fixture builds. Mypy, Ruff and independent review passed. All 43 frozen
source hashes remained unchanged. Evidence: `tmp/scratch/rev407-independent.log`
and `tmp/scratch/rev407-independent.xml`.

The real original-H import was rejected by automatic approval review before any
process started, because that exact project mutation and Save require explicit
owner authorization. A private request and read-only preflight are prepared; the
original remains at revision 7 with seven operations and identical bytes. The
authorization question is pending. Neither the real import nor the configured
private replay ran, and item 2.6j remains open.

### V2 refusal replay and authored facade integration

The replay now also executes steps 19-24 in both rounds through the recorder's
own read/edit functions, with tracing stopped. Each operation must preserve the
revision, unsaved state and typed values of all three observed getters. Only
successful native collection permits reading F and the independent old record;
all twelve restriction outcomes are compared with each, including exception
types/messages, values and signed zero. Getter coverage remains six traced
outputs; refused operations gain no supported coverage.

A test-only fixture entry point reuses the real authored import command and
stops after its first successful import, census and reopened getter checks,
before later E2E revisions or deliberate corruption. The original E2E retains
all eleven checks. Native and facade Python tests verify the V2 getters against
independent authored pre16 observations, established refusal priorities,
unchanged revision/unsaved state/file bytes and stale-handle behavior. A further
authored test runs the generated replay worker itself, including all three
stale-getter refusals and exact trace binding. Its command-summary plan tests
collection only, not private admission or oracle parity. The two Python modules
share their export fixture through `tests/python/conftest.py`.

Validation: 52 passed in 129.32 seconds, none skipped: 45 pure replay tests,
destination (66 checks), import command (11 checks), two V2 native/facade nodes,
one generated-worker node and two public application smoke nodes. Ruff, format,
strict mypy on six affected Python files and independent reviews passed. All
46 frozen files remained unchanged during the sequential native builds and test
run. Logs: `tmp/scratch/rev409-offline.log` and
`tmp/scratch/rev409-offline.xml`; freeze: `tmp/scratch/rev409-source-freeze.json`.
The three fixture checks reuse the command's first checks, not additional
distinct checks in the existing native union of 333.

No original-H import, configured private replay, capability promotion, full-suite
claim, push, PR or archive occurred. Item 2.6j and parents 2.6/3.2 remain open;
the existing original-H mutation authorization question remains pending.

### Original-H import and strict 16-24 replay (2026-11-02, decision 392)

The prepared import first ran on 2026-11-02 with the exe built at 7a4260eb. It
refused with `TARGET_CONTEXT_UNREPRESENTABLE` / `DESTINATION_HOST_SNAPSHOT`, and H
stayed unchanged. Root cause, a production bug: the snapshot bridge writes the
receipt's `signature.params` as observed, so integral floats stay doubles. H's
receipt has three of them. `assets snapshot` stores `SignatureJson` of the derived
request, which writes them as integers. `ExpectedDestination` and
`VerifyHostCapture` compared the raw receipt signature typed with the stored one.
The raw form hashes to a different key; the canonical form hashes to H's stored
key. Authored fixtures always wrote the canonical form, so the bug never showed.
Both guards now compare `SignatureJson(host.Request())`. Every other check is
unchanged.

Regression tests use the bridge-form receipt with authored values. They check that
it differs typed from the stored signature and that both functions accept it. They
also check that a stored signature with the same key, changed back to a double,
still refuses (`DESTINATION_HOST_SNAPSHOT`, `HOST_SOURCE_STATE_MISMATCH`).
Destination checks went from 66 to 69 and transaction checks from 97 to 99. Two
pytest nodes passed; the transaction node was re-run by node id after its new
negative case first expected the wrong refusal reason. Ruff passed. 9router review
of the frozen diff: gpt-6-astra, gpt-6.1-sol, grok-4.6 and kimi-k3 all gave GO.
Kimi's suggested `VerifyHostCapture` negative case was added.
`RequestFromSignature` keeps every parameter and refuses invalid values, so it
drops nothing.

The fixed `zig-out/bin/UzPainter.exe` (SHA-256 `5647ee27...c0c6f4`) ran the
unchanged prepared command once. Result: `status ok`, revision 7 -> 8,
`verified_after_reopen`, entry key `43ca3879...1738`, H SHA-256 now
`19c6e914...81e6`. The strict private replay
(`tests/python/test_filter_context_capture_replay.py`, configured privately under
`%LOCALAPPDATA%\UzPainter`) passed in 1 node. It covers F getters 6/6 and
restrictions 12/12, independent old getters 6/6 and restrictions 12/12, traced
outputs 6/6 and stale refusals 3/3, with the project unchanged. The pre-import
backup was deleted after the replay passed. No capability promotion, parent
2.6/3.2 closure, full-suite claim, push or archive follows from this.

## 8. Acceptance (2026-11-08)

- Decision 393 (accepted 2026-11-02, applied now that phase 3 has resumed) checks 2.6 as a recorded scope split and 3.2 on its own evidence. Prerequisite 1.1 is met outright: `phase2.10_pilot-tunic-recovery` was archived on 2026-11-05.
- Nothing was implemented for the moved methods. Every recorded source has zero presets, zero image inputs and one output, so their behaviour is unrecorded and cannot be inferred under the clean-room rule. They stay release-gap in `tools/capabilities/painter-api-inventory.json` and, as absent documented symbols, raise `AttributeError` (decision 107). `phase3.2_source-graph-presets-inputs` owns them, and `phase3.3_procedural-families` waits on it (decision 393 point 3).
- 3.2: the needed Tier 0 goldens are admitted in the private store, so no probe was authored or recorded and the reference program was not used.
- Evidence: one run on f27d4a83 (`tmp/scratch/seam-acceptance.xml`): 183 passed, 0 failed, 1 deselected. It covers the seam, domain-refusal and admission tests (`tests/procedural/test_proc_backend_seam.py`, 10; the DX12 repeatability case of item 3.3 was deselected because nothing GPU-related changed), the asset library (`test_proc_asset_library.py`, 23), the harness (`tests/parity/proc_cert/`, 125), the facade probes (`test_pyapi_procedural_values.py` 3, `test_pyapi_effect_sources.py` 9, `test_pyapi_substance_sources.py` 5, `test_snapshot_capture_replay.py` 4, strict traced `test_snapshot_capture_replay_v3.py` 3), and the mesh-map loud-failure case (`test_proc_generator_families.py::test_missing_or_invalid_mesh_map_fails_loudly`). The one skip in that run was the private strict Filter replay, which needs `UZP_FILTER_CONTEXT_REPLAY_CONFIG`. Re-run by node id with the private config set, it passed: 1 passed.
- No silent substitution or clamping: `ProceduralSeam::Select` tries the snapshot backend, then the HLSL backend, then refuses (`no backend can serve`, or the HLSL domain refusal). Item 3.1 and 3.6 tests prove the revision is unchanged and nothing is clamped or substituted; the seam, admission and backend sources contain no clamp or nearest-point path.
- No native source, capability entry or recording changed. The archive rests on the affected tests (CLAUDE.md's test-time override of 2026-10-12).
