## 1. Implementation
- [ ] 1.1 `relief`: how far each point of the high stands out of its own smoothed surface, at one or more sizes in centimetres, brought to the UV of the low: furrows below zero, ridges above
- [ ] 1.2 `map`: a baked map (AO, Curvature, Thickness) between two values, or between two percentiles of the region
- [ ] 1.3 A grain over the whole transition of a mask, not only at its edge
- [ ] 1.4 The direction of the folds, so that a grain can run along them
- [ ] 1.5 Compared with the groove, ridge and crevice masks one accepted creature computed with its own script; time at 4096
- [ ] 1.6 The finest band of colour detail in the shadow, measured on one creature against the paint made with its own masks

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [ ] 2.2 Write tests covering the new behavior
- [ ] 2.3 Run tests and confirm they pass
