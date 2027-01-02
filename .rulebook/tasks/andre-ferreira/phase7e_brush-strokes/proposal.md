# Proposal: phase7e_brush-strokes

## Why
The owner, in the window of UzPainter on 2027-01-02: "ta liberado tambem poder fazer pinceladas quando solicitado, ou achar que vai ficar bom, assim vc pode pintar com mais detalhes e exclusividaade". This takes the place of the answer of 2026-10-10 (Q5, decision 019) that left brush strokes out. Needs phase7a (alphas as tips) and phase7c (a line held to the surface).

## What Changes
Strokes of a brush that an agent writes in a paint plan: points on the model with a pressure, and a brush, which is an alpha as its tip, how close the prints are, how they vary and how the paint builds up. They are laid over the surface and not over the sheet, across the cuts of the UV, in the layers that exist, and are worked out again at every size. There is no window to paint by hand.

## Impact
- Affected specs: decision 019
- Affected code: src/surface, src/python/paint_plan.cpp
- Breaking change: NO
- User benefit: Hand-made detail that no mask or tile gives
