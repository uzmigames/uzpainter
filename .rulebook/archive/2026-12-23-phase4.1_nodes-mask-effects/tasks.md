## 0. Closed on 2026-12-23, not finished (decision 440)
- 16 of 17 items were not done. Their boxes stay open below: nothing here says that they were.
- The task belongs to the plan of being equal to the reference program, which decision 439 ended. The owner ordered it archived on 2026-12-23.
- Nothing production does today needs the rest of it.

## 1. Prerequisites
- [x] 1.1 Prerequisites accepted: `phase2.10_pilot-tunic-recovery` (parent input); `phase1.14_compositor-core`, `phase1.24_python-api-facade` and `phase2.8_mcp-server` delivered
  - 2026-12-22: archived with no open item: `.rulebook/archive/2026-11-05-phase2.10_pilot-tunic-recovery/`, `.rulebook/archive/2026-10-12-phase1.14_compositor-core/`, `.rulebook/archive/2026-10-21-phase1.24_python-api-facade/`, `.rulebook/archive/2026-10-20-phase2.8_mcp-server/`.

## 2. Implementation
- [ ] 2.1 `compare_mask` and `color_selection` effect kinds with their documented parameters; insertion only in mask stacks, the documented error elsewhere
- [ ] 2.2 Record the Tier 0 compare-mask and colour-selection goldens through the UzmiGames recorder (twice; blobs private, hashes in `parity/manifests/`) and fit their semantics into `parity/semantics/mask-effects.json`
- [ ] 2.3 Compare-mask kernel: mono-channel, in mask-stack order with its own mode and opacity
- [ ] 2.4 Colour-selection kernel reading the inputs its documented parameters name; a missing or invalid mesh-map binding fails evaluation loudly
- [ ] 2.5 Both kinds in `effect_insert`/`effect_set` for `uzpainter`, the facade and the MCP stack family with set→get readback and recipe-dump entries
- [ ] 2.6 Capability-manifest entries with evidence ids; operation-matrix rows with Python-disabled conformance fixtures

## 3. Tests
- [ ] 3.1 Tier 0 goldens: compare-mask parameter sweeps, exact
- [ ] 3.2 Tier 0 goldens: colour-selection parameter sweeps on an authored ID map, exact
- [ ] 3.3 Tier 0 goldens: both effects ordered with levels, fill and subtraction effects, with mode and opacity, exact
- [ ] 3.4 API probes: insertion into a content stack or the hierarchy raises the documented error without mutation; parameter set→get after save and reopen
- [ ] 3.5 Missing-input test: colour selection with no ID binding fails evaluation explicitly
- [ ] 3.6 Python-disabled MCP conformance fixtures for both kinds

## 4. Acceptance
- [ ] 4.1 Child acceptance met and reported to `phase4.2_remaining-nodes`: compare-mask and colour-selection Tier 0 goldens exact or excepted; manifest updated

## 5. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 5.1 Update or create documentation covering the implementation
- [ ] 5.2 Write tests covering the new behavior
- [ ] 5.3 Run tests and confirm they pass

## 6. Production profile (2026-12-22, decision 433)
- A project of the production profile (`uzp-production-1`, never the default) evaluates the colour selection by UzPainter's own rule, `uncertified` in its receipt. It closes no item here: they ask for the reference program's result, and an exact project keeps its refusals (decision 433 §3). No item is ticked.
- What runs: `insert_color_selection_effect`, `ColorSelectionEffectNode`, `ColorSelectionEffectParams` with readback, and the kernel over the ID map: 1 within `tolerance`, a ramp set by `hardness`, `output_value` and the background. The sRGB decode of the colours is measured; the ramp is a hypothesis.
- Towards 2.4 and 3.5: without an ID map the evaluation fails and names the texture set (`src/evaluator/production_sources.cpp`); no test asserts it yet. MCP `effect_insert` creates the node, but no typed tool sets its parameters (2.5).
- Evidence: `test_a_colour_selection_paints_its_region_only`.
