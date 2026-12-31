# Proposal: phase6_paint-plan

## Why
Every creature is painted by a 320-line script in Assets3D (Pipeline/creature/uz_paint.py) that turns a data file into calls of the reference program, one process per step. The paint is already data; UzPainter only has no command that reads it.

## What Changes
UzPainter.exe paint reads one JSON file (mesh, baked maps, regions by ID colour, layers, masks, glow), builds or updates the project in one process, repaints only the regions asked for, and exports at any size, with the regions not painted yet in grey.

## Impact
- Affected specs: none
- Affected code: src/python/, src/main.cpp, docs
- Breaking change: NO
- User benefit: A creature is painted from one file with one command
