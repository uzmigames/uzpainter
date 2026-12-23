## 1. Implementation
- [x] 1.1 The seconds of each step of a bake that are not rays: reading the high, its tree, coverage, dilation, publication, export; what is repeated for each map is done once. Done: compression of the same map three times (half of the processor's work of a character), the meshes parsed and certified at every map and export (a quarter), hashing (6 %)
- [x] 1.2 AO, Curvature and Thickness cast on the GPU (DirectX ray tracing), chosen by the project's profile; the processor's way unchanged, byte for byte
- [x] 1.3 The maps of both ways compared on three props and one creature: the difference per map, and the paint made from each. Done: Sconce, ShedSkin, Brazier and the common human male, every mean at most 0.004 of an 8-bit step. A paint of the Brazier with the three smart masks that read AO and Curvature, made from each way's maps at 2048: BaseColor 0.0007 and Roughness 0.0008 of a step on average, 0.012 % of the texels over one step (at most 23)
- [x] 1.4 Seconds and processor seconds of a prop's whole bake before and after. Done, one pass with its exports, against the build that already casts on the card: Sconce at 2048 24.2 to 14.1 s (processor 40 to 29 s), ShedSkin 23.9 to 15.4 s (42 to 32 s), the common human male at 4096 229.8 to 137.6 s (248 to 200 s); every map the same bytes
- [x] 1.5 The other sessions warned and their copy renewed (AGENTS.override.md)

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
