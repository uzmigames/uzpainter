## 1. Implementation
- [x] 1.1 Per ID colour: texels, median colour, value, saturation, roughness and metallic percentiles, as JSON
- [x] 1.2 Per layer of the stack: the share of its region where it is visible in the final map
- [x] 1.3 A contact sheet of the maps and the effective masks
  - Note (2026-12-23): on the Abyssal Cinder Tick, rebuilt by its own script in UzPainter, with its accepted 4096 maps: 6 regions and 62 layers measured, two layers named as hidden ("Bone roughness", 7 % of it shows under the darker horn; the empty "Layer 1" at the bottom), one sheet of 68 pictures. 102 s, with another export running.

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
