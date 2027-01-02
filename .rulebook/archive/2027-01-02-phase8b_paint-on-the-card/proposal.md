# Proposal: phase8b_paint-on-the-card

## Why
The same answer of the owner on 2027-01-02: then study moving the computation to the graphics card, which is larger work, and show the gain before going on. Decision 433 keeps projects of the production profile on the processor.

## What Changes
A study with a trial, no switch yet: which steps of a paint can run on the card, how near its result comes to that of the processor, what it gains alone and beside other programs that use the card, and what it needs of decision 433.

## Impact
- Affected specs: decision 433
- Affected code: src/evaluator, src/export, src/python/bind_export.cpp
- Breaking change: NO
- User benefit: Possibly much shorter 4K and 8K paints
