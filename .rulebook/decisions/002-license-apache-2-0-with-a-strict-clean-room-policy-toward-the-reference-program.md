# 2. License: Apache 2.0 with a strict clean-room policy toward the reference program

**Status**: accepted
**Date**: 2026-10-10
**Related Tasks**: phase2_docs-architecture

## Context

Stated by the product owner (André) on 2026-10-10 during the architecture discussion. The discussion had left two routes open: Route A, a derivative port of the vendor's "CONFIDENTIAL" GLSL shader library and shipping captured procedural outputs (highest parity, redistribution exposure); Route B, a clean-room reimplementation from public documentation and literature, calibrated numerically against the reference program's outputs, shipping no vendor content. The owner chose Route B.

## Decision

UzPainter is released under the Apache License 2.0. Nothing in the project may exceed what the reference program's license permits: no direct copying of vendor code, shaders, assets or data. UzPainter only reproduces the reference program's behaviour, which does not infringe copyright in any form.

## Alternatives Considered

- Route A: derivative port of vendor GLSL plus shipped captures — rejected by the owner (license exposure)
- Licensing the graph Engine from the vendor — not pursued

## Consequences

Shaders, compositing, bakers and generators are implemented from public formulas and black-box measurements, never from vendor source. Vendor assets (HDRIs, grunges, smart materials, captured procedural outputs) are never redistributed; reference outputs may be used as local, private test oracles only. Mirroring the documented Python API shape (module, class and function names, signatures) is permitted; the compatibility facade is written from the documented interface, not from the vendor's shipped .py files. Every third-party dependency must be Apache-2.0-compatible and listed with its license. Parity residuals that the clean-room route cannot close are reported as documented gaps, not hidden.
