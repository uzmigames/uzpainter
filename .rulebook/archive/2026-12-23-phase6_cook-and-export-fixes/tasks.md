## 1. Implementation
- [x] 1.1 cook-uzengine cooks an 8-bit set of 256 px and up in the ReleaseFast build, with the bytes of its 16-bit form (`tests/export/test_uze_png_cook.py`, also green with `UZP_TEST_OPTIMIZE=ReleaseFast`: 70 passed with the publication tests, 2026-12-23)
- [x] 1.2 cook-uzengine --negative-z fail|mirror|rgb, with the policy and the count in the receipt (`src/export/EXPORT.md`)
- [x] 1.3 An export tries a fixed name another program holds again for 5 seconds before it fails (`RenameDurable` in `src/export/publish.cpp`; `tests/export/test_export_publication.py`)

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
