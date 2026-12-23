## 1. Implementation
- [x] 1.1 The cause measured: which process, which step, seconds of processor per step: `uv unwrap`, 60 to 80 % of 32 threads; opening the parts takes 0.1 to 15 s, placing the islands took 9 to 277 s
- [x] 1.2 `Pack` finds the same places without computing every row and place again (`src/uv/pack.cpp`)
- [x] 1.3 The same files as before on every prop unwrapped so far, by SHA-256, and the time before and after: 34 of 34, 1734 s to 50 s
- [ ] 1.4 The copy of the program that the asset sessions use holds the corrected version
- [ ] 1.5 The processor time of the other commands those sessions run (bake, paint) measured, and what is worth correcting named. First sight: a prop's bake takes 240 to 640 s of processor, and its ID and Normal maps take 13 to 15 s each beside 19 s for an AO of 64 rays, as if the high were prepared again for every map

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
