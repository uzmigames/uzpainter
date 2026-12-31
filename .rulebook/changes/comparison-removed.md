---
type: removed
---
- The machinery that compared UzPainter with another program is gone: its recordings, tools and tests. The tests that stay hold UzPainter's own expected values.
- `assets snapshot` and `assets import-filter-observation` left the program, because both needed that other program. Projects that already hold a snapshot or an observation open, evaluate and export as before, and `assets bind-snapshot` stays.
