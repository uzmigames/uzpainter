# Proposal: phase6_update-accepted-paint

## Why
A project keeps the version of each smart mask it was painted with, so opening it with a newer program changes nothing. When version 2 of the masks came (2026-12-23), the painting session of Assets3D had to paint three accepted pieces again from `create` (`Docs/analysis/uzpainter-quality-20261223/repaint.py` there), and nothing had told it that its paints used the older masks: the export receipt gives a mask's name, not its version.

## What Changes
A command that writes a copy of a painted project with the current version of UzPainter's own masks, exports it beside the accepted one and says what changed; and a receipt that names the versions.

## Impact
- Affected specs: none
- Affected code: src/evaluator, src/export, src/python, adapters/assets3d
- Breaking change: no
- User benefit: an accepted model gets a better mask in one command, and the original stays as it is
