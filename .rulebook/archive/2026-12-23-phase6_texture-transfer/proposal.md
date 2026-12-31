# Proposal: phase6_texture-transfer

## Why
No tool moves a painted BaseColor, ORM, Emissive or Normal from LOD0's UV to a mesh with another UV, so a deep LOD needs a new paint (Assets3D tool backlog, line B2 of 2026-11-07).

## What Changes
A command that writes the maps of one mesh on the UV of another, on the CPU, with the padding and a coverage report.

## Impact
- Affected specs: none
- Affected code: src/
- Breaking change: no
- User benefit: production of assets without the reference program
