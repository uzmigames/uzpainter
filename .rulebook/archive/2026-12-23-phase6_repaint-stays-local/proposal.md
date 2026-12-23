# Proposal: phase6_repaint-stays-local

## Why
Repainting a region must change that region only. Two differences have no known cause: a few BaseColor and ORM texels far from the repainted hands of the Abyssal Glutton (attempts a1 and a2; a repaired ID map explains part of them), and a Normal map that differs by 1 code of 255 in 4 % of the texels between a Broodling corrected in place and a new project of the same plan.

## What Changes
Find both causes, correct what is a defect, and make `paint --only` say which regions changed.

## Impact
- Affected specs: none
- Affected code: src/python, src/evaluator, src/export
- Breaking change: no
- User benefit: an accepted region cannot change unseen
