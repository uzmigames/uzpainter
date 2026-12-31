# 438. A smart preset is a folder with the recipe of its nodes and its images, inserted as ordinary nodes in one transaction

**Status**: accepted (coordinator decision, 2026-12-23), under the owner's order of 2026-12-22 to finish the open tasks in sequence. It adds a UzPainter feature and relaxes no equality, tolerance or donor rule.
**Date**: 2026-12-23
**Related Tasks**: phase3.5_smart-material-recipes, phase3.4_smart-mask-recipes, phase3.6_smart-presets-projections, phase6_portable-materials

## Context

LAY-11 asks for portable smart-material folders with identical parameters and resources. INT-02 and ARC-14 ask for the MCP tools of smart presets, and the pipeline's `painter_layer_stack.py smart` needs an operation of its own. Until now every one of them was a gap, because the tasks waited for the certified procedural families. The mechanism needs none of them: a preset is a structure of layers and effects, and what it may contain is decided by the project it goes into.

The reference program's own `.spsm` and `.spmsk` files are the vendor's format and the vendor's content (decision 002). They are not read or written.

## Decision

1. **The format is a folder.** `smart-preset.json`, canonical JSON of schema `uzpainter/smart-preset/1`, and `resources/<sha256>.<ext>`. The nodes are written as the project recipe writes them (`src/uzp_core/MANIFEST.md` section 8), with uids renumbered in tree order. The file holds no path and no time, so the same group gives the same bytes on every export.
2. **An inserted preset is ordinary nodes.** One transaction adds the group, or the effects of a mask, and imports the images. The group, or each effect that has no preset of its own, carries `preset_ref {kind, asset, digest}`. Edits keep it: it records the origin and claims nothing about the content.
3. **Nothing is adapted silently.** Another colour management, another normal format, a channel the stack lacks, a changed or missing image and a position in the wrong stack raise `ValueError`. A procedural the project's evaluator profile does not serve raises `UnsupportedProcedural`. Neither commits anything.
4. **The author's evaluator profile is recorded, not required.** `requires.evaluator_profile` says where the preset was made. The rules of the target project decide, node by node, so a preset without procedurals made in a production project goes into an exact one.
5. **Size is kept on request.** A Triplanar scale counts repetitions over the longest side of the mesh. `keep_size` multiplies it by the ratio of the two longest sides, from `extent_cm`, which the export can be told: a mesh file may not say its unit. Off by default: the reference program's insert changes no parameter.
6. **A slot is a layer with an empty black mask and a name.** A material for a horn needs the horn's root, and only the creature has that mask. The convention is the one of Assets3D's material library: a layer `[slot root] Gum` whose mask is black and has no effect paints nothing until it gets an image. The insertion takes one image per key and says which slots stay open. The format does not change, so a folder with slots is also a plain preset.
7. **`apply_smart` is `painter_layer_stack.py smart`** (approved source U-A3D-STACK), native and in one transaction: the same nodes, parameters and maps as the script run through the facade. It uses the production profile's own masks and grunges (decision 433).
8. **The reference program calls keep their meaning.** `insert_smart_material(position, resource)` and `insert_smart_mask(position, resource)` still raise `UnsupportedProcedural` for a reference resource. In the facade they also take a folder path. No status of a `uzpainter` symbol changes; the four new `uzpainter.layerstack` symbols are `pending-evidence` (decision 112).

## Alternatives Considered

- **A single archive file.** Rejected. A folder diffs in Git, and an image is found by its hash without unpacking.
- **Keeping the preset as a linked node that updates with its folder.** Rejected. The reference program's inserted presets are independent copies, and a project must not change because a file outside it did.
- **Refusing a preset made under another evaluator profile.** Rejected. The per-node check is stricter where it matters and lets the rest through.
- **Scaling the details to the mesh by default.** Rejected. The inserted parameters would no longer be the exported ones, which LAY-11 asks for.

## Consequences

- Closed by this feature: the format, the export, the insertion, the MCP tools and `apply_smart` (items of `phase3.5_smart-material-recipes` and `phase3.4_smart-mask-recipes`, each with its test in the task file).
- Still open there: UzmiGames' certified recipes, their comparison with the reference program's recordings, and the private aliases of the reference program's presets. They wait for certified families (`phase3.3_procedural-families`).
- Painted planes, geometry masks and references to nodes outside the preset are not carried. The export refuses them and names the node.
