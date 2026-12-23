# Proposal: phase6_character-paint

## Why
The session that makes the playable characters of Assets3D was asked what they need (2026-12-23). From their design, `Docs/Player-Character-Guide.md`, not from a paint yet: hair cards with an Opacity channel, maps for Unreal and for UzEngine from one project, layers such as scars delivered apart over a plain base, and one stack for several bodies on the same UV sheet. The program paints Opacity by the Python API, but a paint plan has no such channel; a plan exports its Normal map in one format only; and no command exports a layer apart.

## What Changes
A paint plan writes the Opacity channel. `paint`, `update` and the game maps export the Normal map in either format, whatever the project's. A named root layer is exported alone, its colour with its coverage as alpha, for a decal over the base.

## Impact
- Affected specs: none
- Affected code: src/python/paint_plan.cpp, src/python/project_cli.cpp, src/export
- Breaking change: no
- User benefit: a character with hair, scars and two engines from one plan
