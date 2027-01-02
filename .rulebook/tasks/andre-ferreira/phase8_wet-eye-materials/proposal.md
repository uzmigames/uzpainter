# Proposal: phase8_wet-eye-materials

## Why
UzEngine cured the faults of the eyes that were handed over to it (ef3d854f4, e64e8b8de) and says that the owner approved its pictures on 2027-01-02. It asks that UzPainter writes the knob of flesh and the wet edge the way the engine now reads them.

## What Changes
docs/analysis/eyes/eye_engine.py, which writes these two materials, gives both one blended wet material with one picture: the flesh under the shade of the lids in its colour, the cover in its alpha. The notes for the engine say what is cured and how the two are written.

## Impact
- Affected specs: none
- Affected code: docs/analysis/eyes/eye_engine.py
- Breaking change: NO
- User benefit: Eyes whose knob and wet edge melt into the white
