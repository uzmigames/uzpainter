# Proposal: phase6_vein-and-cell-masks

## Why
The owner asks for more veins and more detail (2026-12-23). Seven creatures of Assets3D (Broodback, Broodling, Coilmaw, Colossus, Glutton, Gnawer, Cinder Tick) grow their veins with a copied Python script, `tree` of `Pipeline/creature/masklib.py`, and six of them draw cell borders with `net` of the same file. `UzPainter.exe masks` has neither.

## What Changes
Two measures more in the part-masks recipe (`src/surface/SURFACE.md`): `veins`, a branching tree over the surface, and `cells`, the net of borders between irregular cells. By command, Python and MCP, as the other masks.

## Impact
- Affected specs: none
- Affected code: src/surface
- Breaking change: no
- User benefit: veins and cracks of any creature from a few lines of data
