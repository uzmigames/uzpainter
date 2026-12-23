---
type: added
---
- `UzPainter.exe paint plan.json --out file.uzp` paints a whole creature from one JSON file (`uzpainter/paint/1`, `src/python/PAINT.md`): mesh, baked maps, regions by ID colour, layers, masks and glow. The same command repaints named regions of the project it made (`--only`) and exports the maps (`--maps`), at a small size for a quick look (`--size`). Everything wrong with a plan is said in one message, before anything changes.
