---
type: fixed
---
- `UzPainter.exe uv unwrap` no longer takes every processor for minutes to place the islands. The same UVs come out, byte for byte: 34 meshes went from 1734 s of packing to 50 s, on a quarter of the threads (issue #1). Opening the parts takes less than half of the processor time it took.
- Every command but the preview window runs below normal priority and takes half of the machine's threads unless `--threads` says otherwise. No result changes.
