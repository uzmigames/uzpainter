# 437. The bake publication without a GPU is a fault check met in a production project; the first supported usage is asked of the Normal baker

**Status**: accepted (coordinator decision, 2026-12-22), under the owner's order of that day to finish and archive the open tasks in sequence. It splits scope as decisions 326 and 432 do, and relaxes no equality, tolerance or donor rule.
**Date**: 2026-12-22
**Related Tasks**: phase3.3_baker-evidence-publication, phase3.2_baker-normal, phase3.5_embree-bakers

## Context

Item 3.6 of `phase3.3_baker-evidence-publication` asks that a worker started with an unavailable GPU backend answers `gpu_backend_unavailable` to GPU operations "while an Embree CPU bake still runs and publishes". It was the task's last open item. In November no session bake could publish: every usage is `pending-evidence`, and an exact project refuses such a publication (decision 001). The item's note therefore asked for a usage whose receipt says `supported`, with Normal as the first candidate.

Since decisions 433 and 434 a production project publishes its bakes, with the status kept in the receipt.

## Decision

1. **Item 3.6 is met by a production project.** It checks how the worker behaves without a device: which calls fail, which run, and that a publication is whole. `test_supervisor_bake.py::test_a_production_bake_is_published_without_a_gpu` shows it in a real session, with Python disabled: the GPU tool fails, the AO bake publishes one revision, and the map is still bound after save, close and open.
2. **The other condition moves, unchanged.** That an exact project publishes a usage whose receipt says `supported` on such a worker is item 3.5 of `phase3.2_baker-normal`, the task that can make Normal `supported`. Gate P3-BAKER (`phase3.5_embree-bakers`) requires that task.
3. **Decision 433 section 3 stands.** Item 3.6 is no golden, gap or gate, and no usage, receipt or capability entry changes status through it.

## Alternatives Considered

- **Keep the task open until Normal is exact.** Rejected. Eight baker tasks wait for its evidence, receipt and publication, all of which are done, and none of them reads this condition.
- **Drop the `supported` condition.** Rejected. The exact route has never published a bake, so it has to be shown once.

## Consequences

- `phase3.3_baker-evidence-publication` is archived on 2026-12-22. The prerequisite of the eight `phase3.4_baker-*` tasks that wait for it alone is met; `phase3.4_baker-curvature` also waits for `phase3.2_baker-normal`.
