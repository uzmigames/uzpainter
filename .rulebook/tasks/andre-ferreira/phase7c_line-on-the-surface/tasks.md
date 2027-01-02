## 1. Implementation
- [ ] 1.1 Decision 019 revised by the owner, as a new decision that says what stays out: strokes by hand and their replay
- [ ] 1.2 Points in the plan or from a file (.json and .npz; UzMesh has the lines of the saddle of the griffin as npz), in the axes of the mesh, each brought to the surface; a point too far away is said with its number
- [ ] 1.3 A smooth line through the points, or straight between them; sharp corners by name; open or closed
- [ ] 1.4 Way over the surface and distance from the line for each texel, without a break at the cuts of the UV, and no printing through to the back of a thin piece
- [ ] 1.5 Profile with width and height in mm, a width that changes along the line, and how the two ends run out
- [ ] 1.6 An alpha that repeats along the line: length fitted so that a closed line has no broken one, and how it bends in a corner
- [ ] 1.7 As mask and as relief of the layers that exist, with colour, roughness, metal and emissive; mirror at x = 0
- [ ] 1.8 Lines that cross each other or themselves: which lies on top
- [ ] 1.9 Tests on a plane, a ball, a cylinder, a thin plate and across a cut of the UV; proof on one finished model of ours with a seam and a fillet of metal, a picture from close, shown to the owner
- [ ] 1.10 PAINT.md, CHANGELOG, README and its table of what is out of scope

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [ ] 2.2 Write tests covering the new behavior
- [ ] 2.3 Run tests and confirm they pass
