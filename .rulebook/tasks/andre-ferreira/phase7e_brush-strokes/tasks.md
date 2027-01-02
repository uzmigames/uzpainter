## 1. Implementation
- [ ] 1.1 A new decision takes the place of the part of 019 about strokes, and the documents that say out of scope follow it (README, docs/architecture 01, 04, 09 and 10)
- [ ] 1.2 The brush: tip, size in mm, distance between prints, turn with the way or by chance, how size, strength and colour vary with the pressure and by a seed
- [ ] 1.3 The paint builds up within a stroke and between strokes: amount of one print and most of a whole stroke
- [ ] 1.4 A stroke: points with pressure on the surface, smooth between them; many strokes in one layer, from a file too
- [ ] 1.5 Colour, roughness, metal, emissive and height of a stroke, and strokes that take away
- [ ] 1.6 Strokes that fill a region by themselves: along the way of a part or the form of the surface, with a seed, for a painted look
- [ ] 1.7 The same result with any number of threads; time for a thousand strokes on a 4K sheet
- [ ] 1.8 Tests on simple bodies and across a cut of the UV; proof on one finished model of ours beside the one without strokes, shown to the owner
- [ ] 1.9 PAINT.md, CHANGELOG and README

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [ ] 2.2 Write tests covering the new behavior
- [ ] 2.3 Run tests and confirm they pass
