# 439. The goal is to produce assets without the reference program at the same quality; equality with the reference program is no longer required

**Status**: accepted (owner, 2026-12-23)
**Date**: 2026-12-23
**Related Tasks**: phase3.1_assets3d-cutover, phase3.2_unreal-ue56-packed-preset, phase3.3_unreal-gltf-presets, phase6_cook-and-export-fixes, phase6_portable-materials, phase6_part-masks, phase6_texture-transfer, phase6_paint-review, phase6_color-variants, phase6_faster-export

## Context

Decision 001 and the owner's answer Q1 (2026-10-10) made exact equality with the reference program's output the acceptance rule. The plan of October follows from it: most of its open tasks wait for a reference recording or for the exact formula of a vendor algorithm, and they stayed open while the product became usable. Since decision 433 a production project paints, bakes and exports a creature without the reference program, and Assets3D paints only in UzPainter since 2026-12-22 (commit `fb54dd95` there).

On 2026-12-23 the owner was asked whether to change the plan's goal to "produce without the reference program" and park the equality tasks, and was told what that gives up. The answer: "nao precisamos ficar 100% identicos ao painter a minha ideia era eliminar completamente a necessidade dele e manter padrao de qualidade, o que ja estamos fazendo e ta otimo entao precisamo agora complementar a implementa com ferramentas uteis para a producao dos assets" (we do not need to be 100 % identical to the reference program; the idea was to remove the need for it completely and keep the quality standard, which we already do and which is great; now we need to complement the implementation with tools useful for producing the assets).

## Decision

1. **The goal is production without the reference program, at the quality the accepted assets have.** Work is chosen by what producing assets needs. Quality is judged where the assets are judged: the Assets3D gates and the owner's review.
2. **Equality with the reference program is no longer an acceptance condition.** It replaces decision 001 and answer Q1 as the bar for new work. UzPainter does not claim equality: an export of a production project keeps its `uncertified` list (decision 433).
3. **What is exact stays exact.** The exact profiles, their recorded goldens, their tests, their refusals and the exception register keep their rules. A change that breaks one of those tests is a defect, as before.
4. **The equality tasks wait; they are not deleted.** They move, unchanged, to the rulebook author folder `waiting` (`rulebook task list --author waiting`). `rulebook task reassign <task> <handle>` brings one back. So do the tasks for things production does not use today: the Iray-like render, the GPU baker, UV tiles, the engine fixture and the release reports.
5. **The active list holds production work**, in small tasks that each end with something usable: `phase6_cook-and-export-fixes`, `phase6_portable-materials`, `phase6_part-masks`, `phase6_texture-transfer`, `phase6_paint-review`, `phase6_color-variants`, `phase6_faster-export`. Their ids carry no level (`phase6_<name>`), because `rulebook task create` refuses `phase<N>.<M>_` ids.
6. **The cutover is closed.** The order of 2026-12-22 and this answer take the place of the amendment draft of `phase3.1_assets3d-cutover`: UzPainter paints, and the reference program is not the tool for anything. Certified rounds on the three pilots are no longer asked for. `phase3.2_unreal-ue56-packed-preset` and `phase3.3_unreal-gltf-presets` close too: Unreal gets PNG or TGA, since UE 5.6 imports no block-compressed DDS.

## Consequences

- The clean-room rules (decision 002), the privacy of recorded reference output and the licence rules do not change.
- `docs/roadmap.md`, `docs/dag.md` and `docs/task-index.md` describe the plan of the equality goal. They stay as its record, with a note at the top.
- An asset may look different from what the reference program would give with the same recipe. That is accepted. An asset that looks worse is a defect.
