# Proposal: phase6_bake-on-gpu

## Why
Owner, 2026-12-23: the processes of UzPainter take the processor from everything else; correct them or move them to the GPU. After the unwrap was corrected, the bake is the largest: one prop at 4096, first pass alone, takes 267 s of processor and 71 s on 8 threads. The AO of 64 rays is 22.9 s of it, Curvature 8.8, WorldSpaceNormal 7.6, Normal 7.4, ID 3.1, and the exports after them about 21 s.

## What Changes
Maps that cast many rays per texel are cast by the graphics card when it can trace rays, and what a bake does around its rays is not done again for every map. The processor's bake stays as it is for machines without such a card and for the recorded projects.

## Impact
- Affected specs: none
- Affected code: none
- Breaking change: NO
- User benefit: none
