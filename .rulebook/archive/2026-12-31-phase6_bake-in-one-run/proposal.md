# Proposal: phase6_bake-in-one-run

## Why
The owner, 2026-12-30: "uma revisao na parte de bake o resultado em si e excelente mais demora muito pra fazer", and "pq o bake da llama ta la ja a mo tempao". The bake stage of Assets3D started the program again for every ray length and map.

## What Changes
One run of UzPainter bake makes the seven maps of a texture set, a longer ray that shows the part's own region goes first, and the bake stage of Assets3D calls it once.

## Impact
- Affected specs: none
- Affected code: src/bake; Assets3D/Pipeline/creature/bake_stage.py
- Breaking change: NO
- User benefit: a creature is baked in minutes
