## 1. Implementation
- [ ] 1.1 The cause of the texels that change far from the repainted hands of the Glutton, reproduced on copies. Known (2026-12-23): the project painted again held another ID map (`Body_ID` 436f9ece, accepted 4383753e); at 1024 only finger nails and the skin beside them differed by more than 2 codes, every other region by 1 or 2
- [ ] 1.2 The cause of the 1-code difference of the Normal map between a corrected project and a new one
- [ ] 1.3 What is a defect corrected, with a test that fails before it
- [ ] 1.4 `paint --only ... --maps` compares with the maps already in the folder and reports the changed texels per region
- [ ] 1.5 Test: a region repainted in a project of several regions leaves every texel outside it byte for byte
- [ ] 1.6 Idea of the painting session: the look before and after from the same camera, side by side, with the changed texels marked
- [ ] 1.7 The review of a finished creature in seconds: the 307 layers of the Glutton take 2 to 2.5 minutes at 4096 with 16 threads (1 183 processor seconds, all in the masks of the layers). Tried on 2026-12-23 and not kept: the masks at 1024 (62 to 78 s, and other numbers for the smallest masks), and their images decoded at the same time (little gain). Not looked for: which part of a mask's evaluation takes the time

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [ ] 2.2 Write tests covering the new behavior
- [ ] 2.3 Run tests and confirm they pass
