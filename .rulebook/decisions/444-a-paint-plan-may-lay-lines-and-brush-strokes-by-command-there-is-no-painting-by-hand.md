# 444. A paint plan may lay lines and brush strokes by command; there is no painting by hand

**Status**: accepted
**Date**: 2027-01-02
**Related Tasks**: phase7c_line-on-the-surface

## Context

Decision 019 left brush strokes out of scope (owner question Q5, 2026-10-10), because the public Python API of the reference program does not expose strokes. That reason fell away: UzPainter is a tool of its own, and its paint plans are written by agents. Seams, cords, welds and fillets need a line on the surface, and hand-made detail needs strokes. The owner was asked about lines on 2027-01-02 and chose "Permitir linha por comando". The same day the owner wrote: "ta liberado tambem poder fazer pinceladas quando solicitado, ou achar que vai ficar bom, assim vc pode pintar com mais detalhes e exclusividaade".

## Decision

1. A paint plan may lay a line through points on the model, with a picture that repeats or a profile (task phase7c_line-on-the-surface). 2. A paint plan may lay brush strokes: points with a pressure and a brush, when somebody asks for them or when they make the paint better (task phase7e_brush-strokes). 3. Both are data of the plan, worked out again at every size, and go into the layers that exist. 4. Painting by hand in a window and the recording or replay of strokes of another program stay out of scope. This takes the place of the part of decision 019 about strokes, and of owner question Q5 where it says that there is no stroke engine; the rest of 019 stays.

## Alternatives Considered

- Keep lines and strokes out: rejected by the owner; seams would have to come from the mesh or from a picture in the UV, which breaks at its cuts
- Lines alone: the first answer of the owner, widened by them the same day

## Consequences

The documents that say "out of scope" follow: README, docs/architecture 01, 04, 09 and 10, docs/prd.md, docs/vision.md and docs/open-questions.md. Strokes are described there as decided and not built until phase7e is done.
