## 1. Implementation
- [ ] 1.1 Repeat it through the real path: an exact project with a baked normal map and a height, exported by `UzPainter.exe run` on the card and on the processor, compared
- [ ] 1.2 The cause: memory of the card that is full, order of the work, tiles that are freed too early, or the trial itself
- [ ] 1.3 A failure on the card is an error and never a black or a different map
- [ ] 1.4 Test on the card against the processor for this case

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [ ] 2.2 Write tests covering the new behavior
- [ ] 2.3 Run tests and confirm they pass
