## 1. Implementation
- [x] 1.1 The documents speak of the reference program without its name
- [x] 1.2 The comparison leaves: parity, tools/parity, tests/parity, the files that only served it, and the commands assets snapshot and assets import-filter-observation; our tests keep our own numbers (goldens.json)
- [x] 1.3 The script module is uzpainter, the native one uzpainter_native, the plugins uzpainter_plugins; an export without a folder goes to Documents/UzPainter/export
- [x] 1.4 The tests of every group touched pass after the rename
- [x] 1.5 The new program gives the same files as the copy in Assets3D on real inputs: UV unwrap, bake, maps and review, export by script
- [x] 1.6 Assets3D gets the new program and its nine active scripts the new module name, after the owner's yes and a warning to the open sessions; the replaced version stays beside it
- [x] 1.7 The private recordings in LOCALAPPDATA/UzPainter (parity-store, oracle-work, oracle-inbox) are deleted, once the tests pass without them
- [x] 1.8 The owner is told what Python remains and why, and where the name still stands
- [ ] 1.9 The push, after the owner's yes, and the CI followed to its end

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
