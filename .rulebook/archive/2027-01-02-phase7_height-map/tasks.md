## 1. Implementation
- [x] 1.1 Bake: the plan accepts Height, with limits in cm inward and outward, by region too; measured along the normal of the low with the rays, parts and kin of the plan
- [x] 1.2 Bake: a texel without a hit takes the height next to it, both sides of a UV seam agree, island borders are padded like the other maps, the report says the depth in cm
- [x] 1.3 Bake: a plan without Height gives the same bytes as before
- [x] 1.4 Export: baked and painted height summed in one image, with its depth in cm
- [x] 1.5 UzEngine: the .uzmat gets relief.height and relief.depth
- [x] 1.6 Tried on the Voragem body (read only) and compared with the height that Assets3D made by hand
- [x] 1.7 Docs (BAKE.md, EXPORT.md), CHANGELOG and README
- [x] 1.8 Assets3D answered with the plan field and the commit

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
