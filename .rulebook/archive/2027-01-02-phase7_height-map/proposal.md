# Proposal: phase7_height-map

## Why
Asked by the Assets3D window on 2027-01-01, whose owner said there: "abre o uzpainter e pede essa alteracao" and "uzpainter ja ta exportando height ? pq essas escamas vao ficar bonitas com uma profundidade hem". The bake plan refuses Height, the export has no baked height, and the .uzmat leaves it out as a gap.

## What Changes
Height becomes a map like the others, from the bake plan to the UzEngine material: 16 bits, linear, one channel, 1 the outermost surface and 0 the deepest point, its depth in centimetres in the report and in the relief of the .uzmat. A plan that does not ask for it gives the same bytes as before.

## Impact
- Affected specs: none
- Affected code: src/bake, src/export
- Breaking change: NO
- User benefit: Scales, bark and plates get real depth in UzEngine without a script by hand
