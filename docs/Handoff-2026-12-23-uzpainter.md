# Handoff: UzPainter work list (rewritten 2026-12-23, after the creature plans)

**In one line:** the work list is implemented and committed (not pushed); the new build and adapters are not in `Assets3D/Tools` yet.

## 1. What the owner ordered, still in force
- "comita, atualiza a versao do assets3d pra corrigir as pinturas" (2026-12-23): done, the painting session was told.
- "foca nessas correcoes, quando terminar comita e avisa pra sessao q pediu" (2026-12-23): done and told to the painting session, which confirmed.
- Keep implementing the open list. Decide routine choices alone; pt-BR and short to the owner; the owner pushes; no temporary folders, no worktrees.

## 2. State of the list
1. **One repainted region to five maps in under 30 s: done.** Plate of the Broodling at 1024, on a copy: 18 s (was 36 to 43 s), 5.5 GB (was 12.1 GB).
2. **Many regions in one process: done.** `python -m adapters.assets3d plan WORK --out plan.json`, then `UzPainter.exe paint plan.json --out PROJECT.uzp --only A,B --maps look --size 1024`
   (`adapters/assets3d/MIGRATIONS.md`, M16). All regions or none. Six regions of a copy of the Broodling painted by `uz_paint.py`, with a look: 18.7 s; BaseColor, ORM, AO and Emissive equal
   a new project's from the same plan byte for byte, Normal differs by at most 1 code of 255 in 4 % of the texels (cause not looked for; the two projects order their regions differently).
3. **Exports side by side: done.** `--threads N`, `--memory-gb N` before the command, or `UZP_THREADS`, `UZP_MEMORY_GB`. The share is a plan, not a hard cap. Bakes and UV were not measured with it.
4. **One executable copy for the painters: open, in the Assets3D scripts.** Both copies in `Assets3D/Tools` still have `a05df836...`, without 1 to 3. Putting the new build there waits for the owner.

The painting session also saw a few BaseColor and ORM texels change far from the repainted hands of the Glutton (attempts a1 and a2). Part of it is its own
repaired ID map; the rest has no known cause, and it asks for nothing now.

## 3. State
Release build `zig-out/bin/UzPainter.exe`, sha256 `ace265a274b1b2ab0a0425dc1ef0dfe5a6945dcadb29c2bed3a1b915d57c010f`. The native lock is free.
Kept in `tmp/scratch/`: `test_area.py` and `area-equal.log` (hashes of finished creatures, to compare a changed export).

## 4. Traps
- Refused calls, not to be done another way: creating the Rulebook task `phase6_fast-look`. Ask the owner.
- Wall-clock times are unreliable while other sessions render; compare processor seconds. Never edit native sources during a `zig build`.
