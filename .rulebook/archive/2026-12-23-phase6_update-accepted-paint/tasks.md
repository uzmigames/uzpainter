## 1. Implementation
- [x] 1.1 The export receipt names the version of each of UzPainter's own masks, and the export says when a newer one exists
- [x] 1.2 `UzPainter.exe update <file.uzp> --out <new.uzp> [--maps <folder>] [--size <texels>]`: every mask at its current version, everything else as it was; the given project is only read
- [x] 1.3 Its report lists the layers whose mask changed, and the changed texels per region when the accepted maps are given
- [x] 1.4 The accepted Glutton, its cleaver and the Colossus updated on copies, and compared with the paints made again from `create`. At 1024: the cleaver is the same but for 1 code in a few texels; the Glutton differs in 0.05 % of the BaseColor, by more than 2 codes only at the finger nails, whose ID map was another one; the Colossus was painted again with other values, so it differs (0.7 codes on average in BaseColor). The Glutton at 4096 with the comparison: 41 s
- [x] 1.5 Assets3D adapter: `create` after a refused step says that a project is still open, or starts clean. The message of 2026-12-23 is lost; the refusal is reproduced by the adapter's test, and it now names the session file and what is open in it

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
