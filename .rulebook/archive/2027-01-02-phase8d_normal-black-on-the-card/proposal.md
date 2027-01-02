# Proposal: phase8d_normal-black-on-the-card

## Why
Found on 2027-01-02 in the trial of phase8b: evaluated through GpuTileStore (DX12, RTX 4090, card nearly full with other programs), the combined Normal of a set with a baked normal map comes out black, with no error, before and after 739a9b18, and in one of three runs at 1K the ORM differed in 1.4 % of its values. Exports of exact projects (`UzPainter.exe run`, the worker) use that store. Paint plans and production projects do not.

## What Changes
Find out whether the exports that use the card are wrong or only the trial, and why no error is raised; correct the cause. The patch of the trial is described in docs/analysis/upscaled-textures/README.md.

## Impact
- Affected specs: none
- Affected code: src/evaluator/gpu_store.cpp, src/evaluator/height_to_normal.cpp, src/render
- Breaking change: NO
- User benefit: No silent wrong map from exports on the card
