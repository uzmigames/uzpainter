## 1. Implementation
- [x] 1.1 `relief`: how far each point of the high stands out of its own smoothed surface, at one or more sizes in centimetres, brought to the UV of the low: furrows below zero, ridges above
- [x] 1.2 `map`: a baked map (AO, Curvature, Thickness) between two values, or between two percentiles of the region
- [x] 1.3 A grain over the whole transition of a mask, not only at its edge
- [x] 1.4 The direction of the folds, so that a grain can run along them
- [x] 1.5 Compared with the groove, ridge and crevice masks one accepted creature computed with its own script; time at 4096. Done on the Glutton, eight groups of materials: 41 masks at 4096 in 81 s with 8 threads. Crevice correlates 0.88 to 0.99 with its own (mean difference at most 0.03), groove 0.61 to 0.90, ridge 0.49 to 0.90 (skin 0.49), with nearly the same share of the surface covered. Its script smooths by a number of steps over the vertices, so its size changes with the density of the triangles; `relief` smooths by centimetres. How much of the difference comes from that was not measured: a creature that changes over is looked at again
- [ ] 1.6 The finest band of colour detail in the shadow, measured on one creature against the paint made with its own masks

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
