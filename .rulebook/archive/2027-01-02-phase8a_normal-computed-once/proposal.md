# Proposal: phase8a_normal-computed-once

## Why
The owner in the box on 2027-01-02, after the measurement of docs/analysis/upscaled-textures: "Acelerar o 4K de verdade (Recommended)": first the Normal computed once, with an identical file. It takes 15 of the 50 s of a 4K paint.

## What Changes
A combined virtual normal of a set with a baked normal map is evaluated three times (src/export/virtual_maps.cpp: whole, height alone, channel alone). One evaluation gives all three. The file stays the same byte for byte.

## Impact
- Affected specs: none
- Affected code: src/export/virtual_maps.cpp, src/evaluator
- Breaking change: NO
- User benefit: Shorter 4K and 8K paints, same result
