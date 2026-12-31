# Proposal: phase6_id-map-repair

## Why
The ID map of two creatures was wrong in small places, and it was seen only during the paint: a strap labelled as buckle, nails, patches on the plates. Each got scripts of its own (`Docs/analysis/regions/repair/` of the Abyssal Glutton and of the Abyssal Colossus in Assets3D), and the paint went on over a repaired copy.

## What Changes
A command that finds the small patches of an ID map before the paint and writes a repaired copy.

## Impact
- Affected specs: none
- Affected code: src/surface
- Breaking change: no
- User benefit: wrong borders between materials are found before the paint, not during it
