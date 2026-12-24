## 1. Implementation
- [x] 1.1 The time of one layer's mask by its parts, measured on the Glutton. Tried on 2026-12-23 and not kept: the masks at 1024 (62 to 78 s, and other numbers for the smallest masks), and their images decoded at the same time (little gain). Measured 2026-12-24, 8 threads, 307 layers at 4096: of the 186 s left once the masks shared their inputs, 135 evaluated masks over the whole sheet (18 of them reading their images), 23 turned the tiles into floats and 21 summed the sheet
- [x] 1.2 The review of the regions and maps alone, without the layers, on request: `--layers off`, `layers=False`, MCP `"layers": false`
- [x] 1.3 The part that takes the time made cheaper, with the same report as before on two finished creatures: Glutton 355 to 80 s, Colossus 133 to 58 s (8 threads, against the program of commit fbafe746), the layers and the sheet byte for byte the same

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
