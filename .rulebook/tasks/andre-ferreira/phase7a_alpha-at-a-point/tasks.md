## 1. Implementation
- [ ] 1.1 Format of one alpha written down: the picture, width and length in mm, what black and white mean in mm, and whether it repeats (no, along, both); read from a folder that the plan names, with SHA-256 in the report
- [ ] 1.2 The placing is taken out of marks.cpp as one function that gives, for each texel, the place in the picture; the 24 marks give the same bytes as before
- [ ] 1.3 A mask `alpha` in a layer: one picture at a point, for colour, roughness, metal, emissive and opacity
- [ ] 1.4 A relief from the same picture, in true millimetres, that goes into Normal and into the Height of the plan
- [ ] 1.5 Strongly bent surface: the picture follows the surface by the way over it (SurfaceDistance of strand.h) where the plane of the mark and its reach of 12 mm are not enough; what cannot be laid is said
- [ ] 1.6 Tests on a plane, a ball, a cylinder and across a cut of the UV; refused: no size, a point off the mesh, a changed file
- [ ] 1.7 Proof on one finished model of ours, a picture from close, shown to the owner
- [ ] 1.8 PAINT.md, CHANGELOG and README

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [ ] 2.2 Write tests covering the new behavior
- [ ] 2.3 Run tests and confirm they pass
