# Proposal: phase6_creature-bake

## Why
A creature is baked several times: once with the shortest ray and again with longer ones for the texels that met nothing, and `uz_compose.py` of Assets3D joins the passes. Its high goes through Blender to become an FBX, because the ID bake reads material colours of FBX files only. Of a bake of 24 to 53 s the rays are 13 to 27 s (`src/evaluator/PRODUCTION.md` section 4); the rest is dilation, PNG, hashing and publication.

## What Changes
One bake per creature: a list of ray distances, region colours from a file or a GLB, the rules `uz_compose.py` applies today, and less time after the rays.

## Impact
- Affected specs: none
- Affected code: src/bake, src/mesh
- Breaking change: no
- User benefit: one bake in place of several, without Blender in between
