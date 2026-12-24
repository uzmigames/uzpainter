# Proposal: phase6_material-keeps-detail

## Why
The owner compared two creatures on 2026-12-24 and finds paints made in UzPainter stylised where the Gnawer looks real. Measured cause: to give a material the colour of the concept, a recipe can only cover it with a flat fill. On the Abyssal Gargoyle 12 % of the skin material's colour and 5 % of its roughness are left, 10 % and 8 % on the crust (Gnawer: 30 and 40 %, 20 and 30 %). The program has no way to move a material to another tone and keep its detail.

## What Changes
A swatch layer of a paint plan takes the colour and the roughness it shall have on average, and keeps every variation of its own images. The report of `paint` says how much of each region's material is still visible under fills over the whole region, so that a flat paint is seen before it is reviewed. Plans without the new keys give the same bytes as before.

## Impact
- Affected specs: src/python/PAINT.md
- Affected code: src/python/paint_plan.cpp, src/python/material_tone.{h,cpp}
- Breaking change: NO
- User benefit: Paints keep the real material under the colour of the concept
