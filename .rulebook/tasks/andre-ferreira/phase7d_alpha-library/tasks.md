## 1. Implementation
- [x] 1.1 The owner said where the pictures come from: copies of those of UzMesh in this repository; nothing is read from its folder when the program runs
- [ ] 1.2 The format is the one of UzMesh, one folder per alpha with alpha.json and height.png, and a list with the SHA-256 of each
- [ ] 1.3 A first choice by kind: cloth and weaves, seams and bands first, then leather, metal, damage, scales; each looked at on a surface and thrown out when it is not good
- [ ] 1.4 Where each picture comes from in a provenance file, and the licence checks of the release
- [ ] 1.5 A command that lists and shows them
- [ ] 1.6 Size of the installer before and after
- [ ] 1.7 Guide with a picture of each, painted by UzPainter; the owner has seen it
- [ ] 1.8 Tests: every picture is there, of its hash and size, and repeats without an edge where it says so
- [ ] 1.9 PAINT.md, CHANGELOG and README

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [ ] 2.2 Write tests covering the new behavior
- [ ] 2.3 Run tests and confirm they pass
