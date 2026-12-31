# Proposal: phase6_part-masks

## Why
Every creature writes a masks.py of about 100 lines that computes the same masks in 3D: how far along a horn from root to tip, the distance to another part, the rim of a plate, noise in centimetres (Abyssal Gnawer, Broodling, Broodback, Coilmaw).

## What Changes
UzPainter computes these masks from the low mesh and its parts, by command, Python and MCP, as 16-bit images or directly as a layer's mask.

## Impact
- Affected specs: none
- Affected code: src/
- Breaking change: no
- User benefit: production of assets without the reference program
