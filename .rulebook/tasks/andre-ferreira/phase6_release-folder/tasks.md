## 1. Implementation
- [x] 1.1 A build step writes the release folder: the program, its libraries, Python and `adapters`, licences and notices; no debug files and no test programs
- [x] 1.2 `UzPainter.exe --version`: commit, build mode and production profile
- [x] 1.3 A command renews a copy (`python -m tools.renew_copy`): refuses while a program runs from it or the release is not clean and optimized, shows before `--yes`, replaces file by file, keeps the previous version in one zip, compares every hash
- [x] 1.4 Going back to the previous version with one command (`--back --yes`)
- [x] 1.5 The folder runs `selftest`, a paint plan and an export on a machine without Python, Blender, the reference program or an SDK

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 `docs/release-folder.md` §4; `CHANGELOG.md` under Unreleased, edited directly by the owner's wish
- [x] 2.2 `tests/toolchain/test_renew_copy.py`
- [x] 2.3 13 passed on Windows; not run on Linux
