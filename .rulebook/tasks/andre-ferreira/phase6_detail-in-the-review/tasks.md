## 1. Implementation
- [ ] 1.1 Per region: median gloss, share of the texels under roughness 0.25, and detail in four bands for lightness, roughness and normal, equal to `measure.py` on one creature. `measure.py` counts only what lies 8 texels inside a region: of the Glutton's finger nails that is a quarter (4 021 of 15 535 texels), and with version 2 of the masks its finest colour band fell there (0.47 to 0.29) while the whole nails kept it (1.72 to 1.76). So the report gives the number of texels it counted and also measures a narrow region whole
- [ ] 1.2 The bands also in centimetres, so that creatures of different sizes compare
- [ ] 1.3 A file of accepted ranges per material: the report and the sheet name each region outside them
- [ ] 1.4 One whole creature measured with version 2 of the smart masks against the reference; what is still missing named by region. First numbers, from the painting session (2026-12-23, same layers, version 1 to 2): Glutton skin 1.31 to 1.52, crust 1.41 to 1.68, horns 1.44 to 1.91; Cleaver iron 0.68 to 1.01; Colossus skin 1.28, with other values too, below the accepted creatures (1.48 to 2.46). The Cinder Tick, the one with a reference of the same layers, is not painted again yet
- [ ] 1.5 A texture set of any name: the cleaver of the Glutton (set `Cleaver`), which `measure.py` does not read, measured as the body is

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [ ] 2.2 Write tests covering the new behavior
- [ ] 2.3 Run tests and confirm they pass
