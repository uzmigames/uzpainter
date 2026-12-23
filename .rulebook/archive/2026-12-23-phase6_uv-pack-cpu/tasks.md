## 1. Implementation
- [x] 1.1 The cause measured: which process, which step, seconds of processor per step: `uv unwrap`, 60 to 80 % of 32 threads; opening the parts takes 0.1 to 15 s, placing the islands took 9 to 277 s
- [x] 1.2 `Pack` finds the same places without computing every row and place again (`src/uv/pack.cpp`)
- [x] 1.3 The same files as before on every prop unwrapped so far, by SHA-256, and the time before and after: 34 of 34, 1734 s to 50 s
- [x] 1.4 The copy of the program that the asset sessions use holds the corrected version: both copies at 14:05, sha256 e9305ec3, the one before kept as UzPainter-ace265a2.exe
- [x] 1.5 The processor time of the other commands those sessions run measured, and what is worth correcting named: a prop's bake takes 267 s of processor for its first pass, half of it the AO; it goes to `phase6_bake-on-gpu`. A paint takes 1 to 5 of 32 threads

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
