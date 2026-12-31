## 1. Implementation
- [x] 1.1 A build step writes the release folder: the program, its libraries, Python and `adapters`, licences and notices; no debug files and no test programs
- [x] 1.2 `UzPainter.exe --version`: commit, build mode and production profile
- [ ] 1.3 A command renews a copy: refuses while a program runs from it, replaces file by file, adds new files, keeps the previous executable, compares every hash
- [ ] 1.4 Going back to the previous version with one command
- [x] 1.5 The folder runs `selftest`, a paint plan and an export on a machine without Python, Blender, the reference program or an SDK

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [ ] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [ ] 2.2 Write tests covering the new behavior
- [ ] 2.3 Run tests and confirm they pass
