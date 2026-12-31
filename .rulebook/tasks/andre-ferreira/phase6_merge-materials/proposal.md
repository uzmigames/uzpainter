# Proposal: phase6_merge-materials

## Why
The owner, 2026-12-31: "uma funcao excelente para o uzpainter e a possibilidade de mesclar varios materiais em um unico ... com ele se otimiza o modelo para jogo unificando materiais, meshs ... um trabalho em conjunto entre o uzpainter o uztoolbox". Sizes, in the owner's words: "no maximo 4k para perto, e 2k pra longe, 8k somente para modelo de exposicao quando solicitado, ou bixos muito grandes".

## What Changes
UzToolbox joins the meshes with one new UV and writes a plan; UzPainter merge paints the maps of all the materials into one sheet, near and far, by that plan; UzEngine only calls the two. Contract: docs/analysis/merge-materials/README.md.

## Impact
- Affected specs: none
- Affected code: src/surface; UzToolbox in Assets3D; UzEngine
- Breaking change: NO
- User benefit: an outfit costs the game one material
