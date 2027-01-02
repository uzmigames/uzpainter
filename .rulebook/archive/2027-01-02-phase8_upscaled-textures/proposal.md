# Proposal: phase8_upscaled-textures

## Why
The owner, in the window of UzPainter on 2027-01-02: "nao vale um teste pra usar a funcao de upscaling pra gerar texturas 4k, 8k mais rapido nao ? pergunto pq temos essa opcao no FSR e DLSS, todos os sistemas reclamam que pra gerar textura 4k contigo e lento". Sessions that bake and paint at 4K wait for minutes (docs/lessons.md: a 4096 body took 6 min 42 s to bake).

## What Changes
A test, not a feature yet: where the time of a bake and of a paint at 4K goes, and whether making the maps at 2K and enlarging them to 4K is faster and good enough beside the true 4K, by kind of map. The result decides what is built: enlarging, or taking the time away where it really goes.

## Impact
- Affected specs: none until the owner decides
- Affected code: none in the test; then perhaps src/bake, src/export, src/python/paint_plan.cpp
- Breaking change: NO
- User benefit: Less waiting for 4K and 8K textures
