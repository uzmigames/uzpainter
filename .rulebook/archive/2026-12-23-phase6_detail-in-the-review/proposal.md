# Proposal: phase6_detail-in-the-review

## Why
The owner judges gloss and fine detail ("a pele ficou mais seca", "os modelos no programa de referência tem mais detalhes": the skin got drier, the reference models have more detail). Both are measured by a script outside the program, `uzpainter-quality-20261223/measure.py` in Assets3D, and compared by eye with a table in a guide.

## What Changes
`UzPainter.exe review` measures gloss and detail per region, and names the regions that leave the accepted range.

## Impact
- Affected specs: none
- Affected code: src/review
- Breaking change: no
- User benefit: a dry skin or a flat region is caught before the owner sees it
