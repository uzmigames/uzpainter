# Proposal: phase6_eye-generator

## Why
The owner, 2026-12-31: "precisamos tambem uma melhoria para olhos, o resultado nao e muito bom do que temos hoje". An iris has 38 to 240 texels today and lies on the surface of the ball, without shade of the lids nor a wet edge.

## What Changes
Eyes with maps of their own, made by a generator in UzPainter (pupil, colours, blood, age, seed), on a ball with a cornea, with the shade of the lids and a wet edge made by UzToolbox, and an eye shader in UzEngine. Prototype and pictures: docs/analysis/eyes. No finished model changes before the owner has seen it.

## Impact
- Affected specs: none
- Affected code: a new part of src/; UzToolbox in Assets3D; UzEngine
- Breaking change: NO
- User benefit: eyes that look alive up close
