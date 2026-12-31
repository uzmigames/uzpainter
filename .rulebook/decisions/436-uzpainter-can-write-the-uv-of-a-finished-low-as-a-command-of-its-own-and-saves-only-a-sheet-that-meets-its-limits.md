# 436. UzPainter can write the UV of a finished low, as a command of its own, and saves only a sheet that meets its limits

**Status**: accepted (coordinator decision, 2026-12-22), under the owner's approval of the work. It widens the product's scope and relaxes no equality, tolerance or donor rule: importing, painting, baking and exporting a mesh keep its UV as it came.
**Date**: 2026-12-22
**Related Tasks**: phase3.1_assets3d-cutover

## Context

Until now the UV was an input: UzPainter certifies it and never repacks it (PRJ-01, PRJ-10, `docs/architecture/12-mesh-import.md`). The creatures of Assets3D are lows made of many closed or open parts, and their UV came from another tool, by hand or by a script tuned for each creature. To make a creature from low to textures with UzPainter alone, the UV has to come from here too.

What is asked is measurable: one island per part, no overlap, no flipped or empty triangle, nothing outside the sheet, stretch at most 1.45 on 90 % of the surface and above 2 on at most 3 % of it, 40 px between islands and 20 px to the border at 4096, half of the sheet used.

## Decision

1. **A command, not a step of the import.** `UzPainter.exe uv unwrap <low> --parts <parts.json> --out <dir>` writes a new FBX and GLB with the UV, a picture of the sheet and a report. `uv check <mesh>` measures any UV with the same rules. Neither opens a project, a GPU or a window. A project still never changes the UV it is given.
2. **The part decides the islands.** A connected part becomes one island, cut along the edges that cost least to hide: creases, and surface other parts cover or the camera does not see. The parts file names the parts and gives each its density and, where it helps, its up and the directions it is seen from.
3. **Limits are a condition for saving.** The result is measured after it is written to texels, with the checker that `uv check` uses. If a limit is missed the report says which, no mesh is saved and the command ends with code 1. The limits are the ones above and can be changed in the parts file, where the change is on record.
4. **The mesh is otherwise the same mesh.** Positions, triangles and their order, materials and corner normals are kept. Tangents and binormals stored in the FBX are dropped, because they belong to the UV that was replaced. The input's folder is refused as output, so an accepted file is never overwritten.
5. **Methods from public literature, written here.** Tree-cotree cuts, Tutte's embedding, projected Newton on the symmetric Dirichlet energy and packing on bitmasks. `src/uv/UV.md` states each and its source. No third-party unwrapper is vendored.
6. **The reference program's own unwrap stays refused.** `AutoUnwrapSettings` still raises `NotYetSupported`: this command does not reproduce the reference program's result and does not claim to.

## Alternatives Considered

- **Vendoring xatlas.** Rejected. It splits a part into many charts to keep the stretch low; what is asked is one island per part.
- **Unwrapping at import when a mesh has no UV.** Rejected. The UV would change with the version of UzPainter under a project that is already painted, and bakes and paint would no longer match.
- **Saving a sheet that misses a limit, with a warning.** Rejected. Texturing starts from the file, not from the log.
- **Keeping the tuned scripts of each creature.** Rejected. They need another program and a person who tunes them for each low.

## Consequences

- A creature's low can go from its mesh to its maps without leaving UzPainter.
- On the three lows measured the stretch is at or below that of the UV they were delivered with (`src/uv/UV.md` §8). The Abyssal Cinder Tick needs a lower limit for the sheet used, as its delivered UV does.
- The command covers one sheet per file. UV tiles, several sheets and symmetric parts that share texels are not covered.
- Texture density, parts and seen directions are choices of the person or agent that writes the parts file. With the defaults alone the seams go by crease and visibility only.
- `tests/uv` needs no GPU and runs its own small executable (`zig build uv-tests`).
