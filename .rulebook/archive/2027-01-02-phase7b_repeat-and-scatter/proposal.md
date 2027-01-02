# Proposal: phase7b_repeat-and-scatter

## Why
Part of the owner's request of 2027-01-02 about alphas, splines and stamps (phase7a_alpha-at-a-point has the words). A mark is laid one at a time, by a point written in the plan: a row of rivets or a field of scales needs hundreds of entries. Needs phase7a. NOT to be started before the owner says so in the window of UzPainter.

## What Changes
One entry lays an alpha many times: in a row, in a grid or scattered, inside the region and the mask of its layer. Places that belong to one seed come from src/surface/scatter.h, which already spreads places over a surface for the nets and the veins, the same with any number of threads.

## Impact
- Affected specs: none
- Affected code: src/surface/scatter.*, src/python/paint_plan.cpp
- Breaking change: NO
- User benefit: Rivets, scales, pores and damage over a whole piece from one line of a plan
