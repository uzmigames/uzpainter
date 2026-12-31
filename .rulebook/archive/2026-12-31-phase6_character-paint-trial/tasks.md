## 1. Implementation
- [x] 1.1 The human male painted from a plan with the Opacity of its hair cards, a mark apart, and its Normal map in both formats; with the session that makes the characters
  - Opacity: already used by the other session (`Races/Docs/sources/hair/cards-v1/paint.py`, `atlas/plan.json` in Assets3D); its maps came out of our program byte for byte. Its plan loses the soft edges: coverage 0.352 against 0.368 of the source mask; with the opacity fill also in a region of the ground colour, 0.368 and at most 0.56 code of difference.
  - Mark apart and both normal formats: not used there; tried here on painted-v3 at 2048. Laid over the base, the scar's colour is within 0.8 code and its roughness within 0.6 code of the scar painted in. Green adds up to 255, or 254 on 14 % of the texels; red and blue are the same.
  - At 8192 the other session already paints this body with UzPainter (`painted-v2` and `painted-v3`), so it was not painted again.
- [x] 1.2 A second body painted from a small plan over the common one (17 lines over 957, at 2048: cloth unchanged in every map; Normal, AO, Emissive and the scar's three files the same bytes)
- [x] 1.3 What was missing or wrong corrected, or written down: the soft edge of cards and the rounding of the green stand in `src/python/PAINT.md`; that `look` draws no Opacity stands in `src/preview/PREVIEW.md`, and no task, as the catalogue shows hair
- [x] 1.4 Update or create documentation covering the implementation (user-visible change: a rulebook changelog add fragment, never CHANGELOG.md edits)
- [x] 1.5 Write tests covering the new behavior (`test_the_soft_edge_of_a_card_lies_in_the_region_beside_it`)
- [x] 1.6 Run tests and confirm they pass

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
