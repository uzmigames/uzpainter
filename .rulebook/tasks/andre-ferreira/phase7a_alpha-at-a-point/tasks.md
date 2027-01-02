## 1. Implementation
- [x] 1.1 Format of one alpha written down: the picture, width and length in mm, what black and white mean in mm, and whether it repeats (no, along, both); the same alpha.json and height.png as UzMesh, read from the library of the program or from a folder that the plan names, with SHA-256 in the report
- [x] 1.2 The placing is taken out of marks.cpp as one function that gives, for each texel, the place in the picture; the 24 marks give the same bytes as before
- [x] 1.3 A mask `alpha` in a layer: one picture at a point, for colour, roughness, metal, emissive and opacity
- [x] 1.4 A relief from the same picture, in true millimetres, that goes into Normal and into the Height of the plan
- [x] 1.5 Strongly bent surface: the picture follows the surface by the way over it (SurfaceDistance of strand.h; done by unrolling the surface triangle by triangle) where the plane of the mark and its reach of 12 mm are not enough; what cannot be laid is said
- [x] 1.6 Tests on a plane, a ball, a cylinder and across a cut of the UV; refused: no size, a point off the mesh, a changed file
- [x] 1.7 Proof on one finished model of ours, a picture from close, shown to the owner
- [x] 1.8 PAINT.md, CHANGELOG and README

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation: PAINT.md section 10, CHANGELOG `[Unreleased]` by the owner's rule, README
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
