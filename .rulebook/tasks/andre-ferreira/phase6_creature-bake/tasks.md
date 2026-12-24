## 1. Implementation
- [x] 1.1 A list of ray distances in one bake: a texel without a hit takes the next distance; the receipt counts the texels of each
- [x] 1.2 A longer ray counts only when it meets the material the low face expects, with the exceptions `uz_compose.py` has: a part that may show several materials (`kin`), and sheets that hang free in front (`loose`)
- [x] 1.3 The ID bake takes the region of each face of the high from a file, and the material colours of a GLB
- [x] 1.4 The seven maps of one accepted creature compared with its registered bake: hits, regions and values
- [x] 1.5 The steps after the rays shortened; the whole bake of the 2.5 million triangle pair at 4096 measured before and after
- [x] 1.6 Bakes and `uv unwrap` measured with `--threads` and `--memory-gb`, two side by side

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
