## 1. Implementation
- [x] 1.1 Row: a grid of one row by its steps; the row between two points is a line on the surface and goes to phase7c
- [x] 1.2 Pattern over a region, the aim of the owner (cloth, weave, scales, leather): an alpha that repeats on both sides, by its true size, without a break at the cuts of the UV, along the way of a part or an axis. Grid of single ones: over a region, straight or shifted by half, along the way of a part (`along` of the part masks) or along an axis
- [x] 1.3 Scattered: a seed, the distance between two, and how much size, turn, depth and strength vary; the same result with any number of threads
- [x] 1.4 Only where the region and the mask of the layer are, with the choice to leave out or to cut those that cross a border
- [x] 1.5 Where two overlap: the higher one, the sum, or the later one on top
- [x] 1.6 Several alphas in one entry, drawn by the seed with a share for each
- [x] 1.7 Order and layer by group: each entry is a layer of its own in its region, and `--only` repaints it alone
- [x] 1.8 Limits said in numbers: a scatter that is too dense is refused with its count and the most allowed; 38 s for the trousers at 4K
- [x] 1.9 Tests on simple bodies, across a cut of the UV and on a mirrored mesh; (the mirrored mesh: with phase7f, in the same test file); proof on one finished model of ours, a picture from close, shown to the owner
- [x] 1.10 PAINT.md, CHANGELOG and README

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
