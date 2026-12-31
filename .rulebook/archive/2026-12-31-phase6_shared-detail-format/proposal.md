# Proposal: phase6_shared-detail-format

## Why
The owner, 2026-12-31: "eu quero q vc faca um estudo se existem formatos melhores que o PBR que ussamos hoje, mesmo que precise de um shader customizado ... mesclagem de outras texturas para da mais detalhamento nos modelos sem aumentar tanto o tamanho ... criar um formato proprio para o uzpainter e uzengine ... usando talvez o alpha do ORM".

## What Changes
A material format of our own: PBR stays, the fine grain comes from small tiles shared by the whole game, with a map of weights per model. Study and pictures in docs/analysis/uz-material-format. The owner chose between unnamed pictures: 2 mm a texel in the base sheet, and the shared detail for everything finer.

## Impact
- Affected specs: none
- Affected code: src/export, src/surface, a library of tiles; UzEngine
- Breaking change: NO
- User benefit: finer detail up close with less memory
