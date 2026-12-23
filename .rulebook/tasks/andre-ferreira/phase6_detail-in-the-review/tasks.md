## 1. Implementation
- [ ] 1.1 Per region: median gloss, share of the texels under roughness 0.25, and detail in four bands for lightness, roughness and normal, equal to `measure.py` on one creature
- [ ] 1.2 The bands also in centimetres, so that creatures of different sizes compare
- [ ] 1.3 A file of accepted ranges per material: the report and the sheet name each region outside them
- [ ] 1.4 One whole creature measured with version 2 of the smart masks against the reference; what is still missing named by region
- [ ] 1.5 A texture set of any name: the cleaver of the Glutton (set `Cleaver`), which `measure.py` does not read, measured as the body is

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [ ] 2.2 Write tests covering the new behavior
- [ ] 2.3 Run tests and confirm they pass
