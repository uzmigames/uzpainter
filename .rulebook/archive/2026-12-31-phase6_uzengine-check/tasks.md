## 1. Implementation
- [x] 1.1 The cooked set of one finished creature loaded by UzEngine as an external program; a missing engine is a failure that says so, never a pass (`tools/consumers/uzengine_show.py`)
- [x] 1.2 Each slot of the material checked against the map it should have: colour space, normal convention, channel order of the ORM (`tools/consumers/uzengine.py`; the eleven finished creatures pass)
- [x] 1.3 A swapped map and a wrong colour space are caught, each by a test (`tests/export/test_uzengine_consumer.py`)
- [x] 1.4 A picture from UzEngine beside the look of the same creature, same camera (`docs/analysis/uzengine-check/glutton.jpg`)
- [x] 1.5 The gaps listed, each with the program it belongs to (`docs/analysis/uzengine-check/README.md`)

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
