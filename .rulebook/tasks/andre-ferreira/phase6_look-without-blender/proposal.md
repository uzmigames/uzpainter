# Proposal: phase6_look-without-blender

## Why
A repainted region reaches its five maps in 18 s, and then every look at it starts Blender (`Pipeline/creature/paint_look.py` in Assets3D). The preview of UzPainter already draws a lit mesh without a window, but only of an open project and one camera at a time.

## What Changes
A command that draws a painted model from a table of views: lit and base colour only, on one sheet, from a project or from a folder of maps.

## Impact
- Affected specs: none
- Affected code: src/preview, src/python
- Breaking change: no
- User benefit: paint, look and correct in one program
