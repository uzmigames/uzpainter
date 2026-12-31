# 434. A production project bakes the seven mesh maps of a creature by UzPainter's own rules, in centimetres, and shows what its rays missed

**Status**: accepted (coordinator decision, 2026-12-22). It serves the owner's request of that day: the maps of a new Assets3D creature are baked by UzPainter alone, without the Toolbox. It relaxes no equality, tolerance or donor rule: every exact profile, golden, gate and refusal stays as it was.
**Date**: 2026-12-22
**Related Tasks**: phase3.2_baker-normal, phase3.4_baker-position, phase3.4_baker-world-space-normal, phase3.4_baker-thickness, phase3.4_baker-curvature, phase3.5_embree-bakers

## Context

Decision 433 lets a production project bind the bakes of Normal, AO and ID. A creature's masks also read Curvature, Position and Thickness, and its tools read WorldSpaceNormal. Position and WorldSpaceNormal were cast and never published, because no recording fixes their file format (decision 337). Thickness kept one record per ray, bounded at 2^26 rays, which a 4096 map exceeds with four rays a texel (decision 341). Curvature had no baker.

Two more things stopped a real creature. Its files are in metres with turned objects, as Blender writes them: a Normal bake refused the turned low, and the reference program's ranges for the ray distances are fractions of the bounding box, so a cage of 0.3 cm could not be stored. And the texels whose rays met nothing were counted but could not be seen.

UzmiGames' own Toolbox bakes the same maps (`bake.maps`), and the accepted creatures were painted with them.

## Decision

1. **Own rules, in one file.** `src/bake/production_maps.h` states a rule for each of the four maps, for the neutral values of misses and for the averages of sub-samples and dilation. Only a request of the production profile reaches them. The rays, samples, matching and part order are the exact bakers'.
2. **The conventions are the ones the masks already read** (`src/procedural/generators.h`) and the Toolbox writes: Curvature 0.5 flat and above where convex; Thickness bright where thick; Position 0 to 1 over the box, x to R, y to G, z to B; WorldSpaceNormal 0.5 n + 0.5 in scene axes. The files hold 16 bits.
3. **Rays are reduced to one value per texel as they are cast,** so a map costs the same memory with any number of rays.
4. **Distances in centimetres.** A production project accepts a distance above the reference program's range. With its relative switch off it is in centimetres, converted by the unit the mesh file states. With the switch on, the bake refuses such a number and names the switch: 0.3 of a creature's size would otherwise be a silent, wrong cage.
5. **Turned objects bake.** The low's tangent frames follow their object into the scene.
6. **Misses are neutral, counted and drawn.** They are never filled from neighbours, so a hole in the high surface stays visible. The receipt names their number and the hash of their picture; `uzpainter.baking.misses` and `save_miss_image` give both to a script.
7. **Nothing is certified.** The bake receipt lists every usage under `uncertified` with its rule, the bindings keep `parity_status`, the export receipts list the maps as decision 433 does, and no capability entry becomes `supported`.

## Findings of the first pilot

A pilot bake of another creature with thin plates (5.2 million high triangles, 4096, 4 mm in front and behind) reported three things.

1. **0.69 % of the texels missed, against 0.07 % in the Toolbox, most under thin plates.** The rule is not at fault; the distances were not the Toolbox's, which had 6 mm in front and 14 mm behind. With those, UzPainter misses 7,300 texels and the Toolbox 7,302, of which 7,299 are the same. The rear distance is what matters: 4 mm in front with 14 mm behind already leaves 12,871 of 73,675. In 89 % of the texels the longer distances recover, the high lies 4 to 14 mm behind the low (4.7 mm at the median), so the ray ended before the surface; in the other 11 % it lies more than 4 mm in front. Neither the direction of the rays nor a rejected back face is the cause: `IgnoreBackface`, on by default, lets a ray pass through back faces, as the Toolbox does. Nothing changed in the baker; the picture of the misses now shows such a hole.
2. **`SmoothNormals` on and off gave the same ID hits.** The option is read. That low has no position with two normals, so there is nothing to average: the ID map is identical and the Normal map differs in 210 texels. On a hard-edged low the hits differ, and equal the exact bake's (native case `production_bevel`).
3. **Normal and ID refused `SubSampling` and `DilationWidth`.** Production serves both on every map, listed as uncertified. The gutter of an ID map is a mean of its neighbours, so it can hold a colour no material has.

## Alternatives Considered

- **Keep the Toolbox as the baker and import its maps.** Rejected by the request: the creature's maps are to come from UzPainter alone. It stays the reference the result is compared with.
- **Publish the float32 maps.** Rejected. The masks, the generators and the pass-through export read 8 or 16-bit PNG maps.
- **Store the rays of Thickness and reduce them later.** Rejected. At 4096 with 16 rays a texel they take more than a gigabyte and serve no reader; the evidence request of decision 341 still keeps them.
- **Fill the misses from their neighbours.** Rejected. It hides the holes the count exists to show. The Toolbox spreads them with the padding; that is a difference between the two.
- **Read a distance above the range as centimetres whatever the switch says.** Rejected. The same number would mean two things.

## Consequences

- `BakeRequest`, `BakeResult` and the receipt gain fields only a production bake fills. An exact bake's settings hash, receipt and maps keep their bytes (native cases `production_bevel`, `production_receipt`).
- A map baked before this decision stays as it is in its project. Baking it again gives Normal and AO neutral values and the dilation on their misses and gutters.
- A change to any of these rules that alters texels needs a new profile id, once a project was delivered with this one (decision 433).
- A finished job no longer keeps what its body held (`src/python/jobs.cpp`). A moved-from `std::function` kept its target, so after any bake the job list held the project's store and the maps in memory, and opening the saved project again in the same process failed with "store: locked". `test_the_seven_maps_bake_in_centimetres` reopens the project after its bake and failed there without the change. It applies to every job of every profile, and alters no output.
- The Normal map follows the project's tangent space, per vertex unless the script asks otherwise. The Toolbox computes the bitangent per fragment; with `TangentSpace.PerFragment` the two maps agree to 0.003 codes on average, per vertex to 0.37. The setting has to be the one of the renderer that reads the map.
- Still refused in a production project: Height, BentNormals and Opacity, the Automatic cage, `ApplyDiffusion`, Position and Thickness without a normalisation, and asymmetric Curvature bounds.
- Evidence: the native cases `production_*`, `tests/python/test_production_bake.py`, and the comparison with the Toolbox in `src/evaluator/PRODUCTION.md` section 4.
