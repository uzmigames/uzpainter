# Proposal: phase6_own-program-no-comparison

## Why
The owner, 2026-12-30: "pode apagar todas as referencias do substance painter do projeto, n faz sentido fica mantendo nome de concorrente no projeto", and "c o projeto e todo c++ pq tem tanto script pyton perdido, da um cleanup disso". The comparison with the other program held about 560 of the 905 Python files and 68 MB of recordings.

## What Changes
The comparison and its Python leave the project, our own tests keep our own expected values, the script module is called uzpainter, and the other program is named only in docs/licensing-and-clean-room.md. The active Assets3D scripts follow the new module name on the same day. Decided by the owner in the question box on 2026-12-30 and 2026-12-31.

## Impact
- Affected specs: none
- Affected code: python/, src/, tests/, tools/, docs/; Assets3D/Pipeline and Assets3D/Tools/uzpainter
- Breaking change: yes: scripts import uzpainter
- User benefit: a project that stands on its own, with far fewer files
