# Proposal: phase7c_line-on-the-surface

## Why
Part of the owner's request of 2027-01-02 about alphas, splines and stamps (phase7a_alpha-at-a-point has the words). Checked in the code of d427377d: nothing paints along a line that is given. What comes near: the veins (src/surface/veins.h) find their own way over the surface, `around` measures from a straight axis, and `along` from the root of a part to its tip. Needs phase7a. Decision 019 leaves brush strokes and a stroke engine out of scope: the owner has to revise it first. NOT to be started before the owner says so in the window of UzPainter.

## What Changes
A line through points in space, held to the surface, across the cuts of the UV, with a width in millimetres. It carries a profile (round, flat, groove, pointed) or an alpha that repeats along it: a seam, a cord, a crease, a weld, a long scratch, a fillet of metal, a painted drawing. It is a recipe in the plan that is worked out again at every size, like a mask, and not pixels of a hand-held brush.

## Impact
- Affected specs: decision 019
- Affected code: src/surface, src/python/paint_plan.cpp
- Breaking change: NO
- User benefit: Seams, cords, welds and drawn ornaments on a finished mesh without modelling them
