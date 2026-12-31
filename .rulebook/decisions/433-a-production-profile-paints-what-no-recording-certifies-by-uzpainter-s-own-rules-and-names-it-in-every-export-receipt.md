# 433. A production profile paints what no recording certifies by UzPainter's own rules, and names it in every export receipt

**Status**: accepted (coordinator decision, 2026-12-22). It serves the owner's request of that day: update UzPainter so that a creature of Assets3D can be textured at the accepted quality without the reference program. It relaxes no equality, tolerance or donor rule: every exact profile, golden and gate stays as it was.
**Date**: 2026-12-22
**Related Tasks**: phase3.2_proc-generator-families, phase3.3_procedural-families, phase3.4_smart-projections, phase3.6_smart-presets-projections, phase4.1_nodes-mask-effects

## Context

UzPainter refuses every operation that has no recording to answer to (decisions 081 and 082). That keeps the parity contract honest, but no creature of Assets3D could be painted: the stacks of `Pipeline/mcp/painter_layer_stack.py` need colour selections over the ID map, Triplanar projections, four smart masks and six grunges, and all of them were refused, as was the ID bake those selections read.

Two of those families cannot become exact. The grunges and the smart masks' breakups are vendor `.sbsar` graphs, with no clean-room route (decisions 427, 429 and 432). The only served route, a project-private snapshot, needs the reference program installed, which is what the owner wants to stop needing.

## Decision

1. **A second kind of profile.** `uzp-production-1` is the arithmetic of `painter-12.1-isolated-coverage-weights` with one more field, `EvaluatorProfile::production`. Every recorded operation keeps its recorded arithmetic. An operation the exact profiles refuse is evaluated by a rule of UzPainter's own where one is written (`src/evaluator/PRODUCTION.md` §2), and is still refused where none is.
2. **Never the default, always named.** A project gets the profile on request only, its file stores the id, and every export receipt lists each use outside the recordings under `uncertified`, with an open item in the manifest block. A certified production round of the Assets3D adapter refuses the profile.
3. **It certifies nothing.** No capability entry becomes `supported` through it: the entries are `pending-evidence` in the context `profile:uzp-production-1`. Its files are not parity evidence and never close a golden, a gap or a gate.
4. **Clean room.** The rules come from public documentation and from black-box observation of exports the owner's team made. The patterns and the masks are written from scratch, to serve the same purpose. They are not the reference program's images and are not presented as such. No reference output, and no pixel derived from one, enters the repository; `PRODUCTION.md` §4 states numbers only.
5. **Names.** In a production project `resource.search` answers the ten names the pipeline uses with UzPainter's own assets, so a script written for the reference program runs unchanged. The answer carries UzPainter's `uzasset://` identity, not the reference asset's.
6. **The script's save path.** Scripts of the pipeline save to the `.spp` path they were written for. `save_as` with `replace_existing` therefore refuses to replace a non-empty file that is not a UzPainter project, under every profile.

## Alternatives Considered

- **Relaxing the exact profile.** Rejected. Its refusals are the parity contract's evidence boundary, and a silent approximation is what decisions 081 and 082 exist to prevent.
- **Snapshots of the ten assets from the user's reference program.** Rejected for this purpose. They would match the reference program better, but each new mesh and resolution needs the reference program again (decision 429 §3).
- **Rewriting the pipeline's stacks around the refused operations.** Rejected. The acceptance test is the creature's own accepted script.
- **Approximating silently, with a note in the documentation.** Rejected. The receipt is what a reader of the files has.

## Consequences

- A creature's own `paint.py` runs without the reference program: `python -m adapters.assets3d paint` (`adapters/assets3d/MIGRATIONS.md` M15).
- The same instructions do not give the same texels where a grunge or a smart mask is involved. The placement, the colours and the amount are close; the image of the breakup is another one.
- When a family becomes exact, its rule leaves the production list and the recorded arithmetic takes over. A change to any production rule that alters texels needs a new profile id, once a project was delivered with this one.
- Evidence: `tests/python/test_production_profile.py`, `tests/adapters/assets3d/test_paint_script.py`, `tests/store/save_test.cpp`, and the measured closeness in `src/evaluator/PRODUCTION.md` §4.
