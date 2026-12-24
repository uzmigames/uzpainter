# Proposal: phase6_quick-review

## Why
The review of a finished creature takes 2 to 2.5 minutes at 4096 with 16 threads: 1 183 processor seconds for the 307 layers of the Abyssal Glutton, all of it in the masks of the layers. It is read after every repaint.

## What Changes
Find which part of a mask's evaluation takes the time, and either make it cheaper or let the review skip the layers when only the numbers of the maps are wanted.

## Impact
- Affected specs: none
- Affected code: src/python/review.cpp, src/evaluator
- Breaking change: no
- User benefit: a paint is reviewed while it is being painted
