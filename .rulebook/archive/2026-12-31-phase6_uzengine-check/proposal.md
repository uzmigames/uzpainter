# Proposal: phase6_uzengine-check

## Why
The owner wants the first finished models tested in UzEngine ("depois q vc consegui terminar pelo menos 1 modelo a gente inicia os teste e harmonizacao com a uzengine": once you finish at least one model we start the tests and the harmonisation with UzEngine). Several creatures are finished and `cook-uzengine` writes their set, but nothing checks that the engine loads it and shows it right.

## What Changes
One finished creature loaded by UzEngine's own program, its bindings checked and its picture compared.

## Impact
- Affected specs: none
- Affected code: tools, src/export
- Breaking change: no
- User benefit: a delivered set is known to work in the engine it is made for
