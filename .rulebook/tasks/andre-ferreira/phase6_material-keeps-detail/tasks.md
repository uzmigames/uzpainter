## 1. Implementation
- [x] 1.1 A swatch layer takes `tone` (colour), `rough` (mean roughness) and `detail` (strength of its own variation, 1 when absent); the images are toned from their own mean, in linear light, at 16 bits
- [x] 1.2 The report of `paint` gives, by region, the share of the material's colour and roughness left under unmasked fills
- [x] 1.3 Tests on synthetic swatches: the mean reaches the asked tone, the relative detail stays, a flat fill of the same tone loses it; a plan without the keys gives the same maps, byte for byte, as the build before
- [ ] 1.4 Trial on a copy of the Abyssal Gargoyle's recipe, compared by region with the accepted Gnawer (needs the owner's word: automatic check refused it on 2026-12-24)
- [x] 1.5 The same for paints made through the Python API, which is the route of the creature runner in Assets3D

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
