# Proposal: phase6_look-keeps-relief

## Why
The owner compared two creatures on 2026-12-24: the crust painted in UzPainter looks smooth, like plastic. The pictures of `look` draw every slope over about 45 degrees as a flat surface, so a crust shows flat grey patches that its maps do not have. The Gnawer's maps show the same patches in the same command.

## What Changes
The preview uses the normal of the maps as it is. Where the reflection would point into the model, it shows the light of the surface beside the point in place of the dark lower environment (decision 441).

## Impact
- Affected specs: src/preview/PREVIEW.md, docs/architecture/07-preview-and-render-parity.md
- Affected code: src/preview/shaders/viewport.hlsl
- Breaking change: NO
- User benefit: The picture of a paint shows the relief that the engine will show
