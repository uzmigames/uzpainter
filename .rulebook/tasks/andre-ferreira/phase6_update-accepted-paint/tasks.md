## 1. Implementation
- [ ] 1.1 The export receipt names the version of each of UzPainter's own masks, and the export says when a newer one exists
- [ ] 1.2 `UzPainter.exe update <file.uzp> --out <new.uzp> [--maps <folder>] [--size <texels>]`: every mask at its current version, everything else as it was; the given project is only read
- [ ] 1.3 Its report lists the layers whose mask changed, and the changed texels per region when the accepted maps are given
- [ ] 1.4 The accepted Glutton, its cleaver and the Colossus updated on copies, and compared with the paints made again from `create`
- [ ] 1.5 Assets3D adapter: `create` after a refused step says that a project is still open, or starts clean; reproduced first (the cleaver, 2026-12-23)

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [ ] 2.2 Write tests covering the new behavior
- [ ] 2.3 Run tests and confirm they pass
