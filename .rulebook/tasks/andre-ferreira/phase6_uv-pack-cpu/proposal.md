# Proposal: phase6_uv-pack-cpu

## Why
Owner, 2026-12-23: UzPainter processes took 60 % of the processor and held up the making of assets. The cause was `uv unwrap`: its packing laid 768 sheets, and for each island computed every free place of every row again, on all 32 threads. A mesh of 7 islands took 12 s and one of 34 islands 277 s, and the asset sessions run several at once.

## What Changes
The packing finds the same places with a small part of the work: the spans that a run of cells can hit are kept per row at every power of two, a row is looked at only up to where it can still win, and it is left as soon as no cell of it is free. The UVs, the report and the pictures stay the same bytes.

## Impact
- Affected specs: none
- Affected code: none
- Breaking change: NO
- User benefit: none
