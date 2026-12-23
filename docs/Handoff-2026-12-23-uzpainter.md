# Handoff: UzPainter work list (rewritten 2026-12-23, 08:40 local, UTC-3)

**In one line:** the faster export, the `paint <plan.json>` command and version 2 of the smart masks are committed (not pushed) and in use in Assets3D; the four items of section 2 are open.

## 1. What the owner ordered, still in force
- "comita, atualiza a versao do assets3d pra corrigir as pinturas" (2026-12-23): done, the painting session was told.
- "foca nessas correcoes, quando terminar comita e avisa pra sessao q pediu" (2026-12-23): done and told to the painting session, which confirmed.
- Keep implementing the open list. Decide routine choices alone; pt-BR and short to the owner; the owner pushes; no temporary folders, no worktrees.

## 2. Open, in order
1. **One repainted region to five maps in under 30 s: not measured.** A whole export at 1024 takes 36 to 39 s on a busy machine. The measuring script was refused (section 4).
2. **Paint many regions in one session:** a list of steps; steps before a failure stay saved. `region:A:B:C` of the Assets3D adapter already paints in one process.
3. **Exports side by side:** `--threads N` and `--memory-gb N`, read beside `--no-cache` in `src/main.cpp`. Thread counts: `std::thread::hardware_concurrency()` in `src/evaluator/parallel.h`,
   `src/export/bc_encoder.cpp`, `src/uv/piece.cpp`, `src/bake/embree_baker.cpp`; memory: `HostLimits()` in `src/evaluator/evaluator.cpp`. Measure the peak at 4096.
4. **One executable copy for the painters:** both copies in `Assets3D/Tools` (`uzpainter`, `uzpainter-fast`) have this build since 08:38; the old executables are kept beside it
   (`UzPainter-3d19f0c3.exe`, `UzPainter-5bddf478.exe`). Old against new: UV of the Glutton body and cleaver and the Broodling bake (seven maps, 1024, first ray pass) are equal byte for byte.
   Painting a region was not compared. Joining the two folders is a change in the Assets3D scripts.

The painting session also saw a few BaseColor and ORM texels change far from the repainted hands of the Glutton (attempts a1 and a2). Part of it is its own
repaired ID map; the rest has no known cause, and it asks for nothing now.

## 3. State
Release build `zig-out/bin/UzPainter.exe`, sha256 `a05df83694f4d608e32aceee43c115c9894f7287f8c35615153e701677d4df04`. The native lock is free.
Kept in `tmp/scratch/`: `test_area.py`, `area-equal.log` (hashes of finished creatures), `test_broodling.py`, `broodling_plan.py`, `broodling-plan.json`.

## 4. Traps
- Refused calls, not to be done another way: creating the Rulebook task `phase6_fast-look`; the script that repainted one region under `tools.profile_process`. Ask the owner.
- Wall-clock times are unreliable while other sessions render; compare processor seconds. Never edit native sources during a `zig build`.
