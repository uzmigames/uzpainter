# 29. Oracle capture may drive the reference program's UI by automation when the documented API cannot reach a setting

**Status**: accepted
**Date**: 2026-10-10
**Related Tasks**: phase0.6_render-reference-procedure

## Context

Owner, 2026-10-10, answering the Iray capture question: "vc tem acesso ao programa de referência e pode fazer isso sozinho". The Assets3D collaboration protocol forbids mouse/keyboard/focus control of the shared reference program to protect sessions people are watching; the owner's authorization applies to UzPainter oracle sessions only.

## Decision

When a reference setting needed for an oracle capture is exposed only in the reference program's UI panels (e.g. Iray samples, time, denoiser, seed, viewer, post effects, Save Render), an agent may operate the reference program's UI through Windows UI automation and screenshots instead of an owner-operated session. This is black-box observation of the reference program's behaviour, not access to vendor code.

## Consequences

Conditions: hold the Assets3D reference lock; only when no other reference process runs; throwaway projects from authored fixtures only; never touch Assets3D projects; screenshots and readbacks of the reference program's UI are private oracle data (never committed); every UI-operated value is recorded in the operator-recorded settings sheet with how it was set and verified; UI-automation tooling is a dev-only dependency, never shipped.
