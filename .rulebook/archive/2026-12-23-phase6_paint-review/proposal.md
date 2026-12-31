# Proposal: phase6_paint-review

## Why
Each creature copies a record.py and a sheet.py to measure the exported maps per material and to put them side by side, and the pipeline has no check that a material survived the layers above it (Assets3D tool backlog, line P2 of 2026-11-09).

## What Changes
One command that reads an exported set and the ID map and writes the numbers per material, the visible share of each layer and a contact sheet.

## Impact
- Affected specs: none
- Affected code: src/
- Breaking change: no
- User benefit: production of assets without the reference program
