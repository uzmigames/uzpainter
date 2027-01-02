## 1. Implementation
- [x] 1.1 Release build of the commit, without uncommitted changes — 739a9b18, `zig-out/release`, 2027-01-02
- [x] 1.2 Proof on real inputs of Assets3D: paint and bake with the copy in use and the new program, the same bytes or an explained difference — `tools/consumers/same_results.py`: 3 passed, every image the same bytes; only reports differ (times, version)
- [x] 1.3 Every open session of Assets3D warned about ten minutes before, with what changes — 2027-01-02 06:12; its session asked to wait until the griffin is painted
- [ ] 1.4 The copy in Assets3D/Tools/uzpainter renewed while nothing runs from it; the replaced version kept as a zip beside it
- [x] 1.5 UzEngine: its submodule tools/uzpainter to the same commit, by its session or with its agreement — done by the session of UzEngine: 739a9b18 committed on its main, `test_asset_tools.py` 25 run, OK, 5 skipped; its push goes with the next one of the owner
- [ ] 1.6 Both checked with --version and a small run; the owner and the sessions told

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [ ] 2.2 Write tests covering the new behavior
- [ ] 2.3 Run tests and confirm they pass
