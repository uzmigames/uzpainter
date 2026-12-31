# 435. A production mask runs UzPainter's own clouds, Ambient Occlusion generator and Blur under the reference program's names

**Status**: accepted (coordinator decision, 2026-12-22), under the owner's approval of the work. It extends decision 433 and relaxes no equality, tolerance or donor rule: every exact profile, golden and gate stays as it was.
**Date**: 2026-12-22
**Related Tasks**: phase3.2_proc-filter-families, phase3.2_proc-generator-families, phase3.3_procedural-families

## Context

The materials library of Assets3D (`SmartMaterials/`) is written in the reference program's calls. Run in a production project it left layers out for three reasons, each a refusal: the grunges `noise_clouds_1`, `noise_clouds_2` and `noise_clouds_3`, the generator Ambient Occlusion, and a Blur over a grunge in a mask. A creature painted with those materials lost its mottling, its contact shadows and the halo around its veins.

The clouds are vendor `.sbsar` graphs, with no clean-room route (decision 432). The generator is certified only as `generator/occlusion@2`: 16-bit codes, a map of the output's size, no parameter but the two inverts (decision 424). No Blur is certified beyond the one configuration decision 346 records.

## Decision

1. **Three clouds of UzPainter's own.** `drift-mottle` (broad and soft), `curdle-mottle` (ragged, down to a few texels) and `ridge-mottle` (contrasted, with bright ridges) answer the three names. They are fractal gradient noise (Perlin 2002), bent by more of it, on a lattice that repeats, and ranked into a normal distribution about 1/2 of deviation 0.13, 0.15 and 0.25. That distribution is a choice, not a measurement: it makes the levels the materials set select a third to two fifths of the surface. No image of the reference's clouds was looked at, and none of the three resembles one on purpose.
2. **An Ambient Occlusion generator over the AO map.** With only its inverts set it gives the certified values: the 16-bit code, or its complement. A map of 8 bits or of another size, the balances, the contrasts and the blurs follow rules of ours, stated in `src/evaluator/production_effects.h`. It takes the reference's eight parameters by name, with the reference's defaults: as inserted it is white where the surface is open.
3. **A Blur in a mask.** A Gaussian of the whole mask below it, sigma `intensity` / 512 of the sheet, wrapping at the borders. The unit is ours: 4 texels at 2048 and 8 at 4096 for intensity 1, so a material looks the same at both.
4. **Under the names a script uses.** In a production project `resource.search` answers the names, and the identifiers a script writes itself (`ResourceID("starter_assets", "blur/blur")`) name the same assets. `insert_generator_effect`, `insert_filter_effect`, `get_source`, `get_parameters` and `set_parameters` run unchanged. Every use is listed under `uncertified` in the receipt.
5. **Masks only.** A generator or a filter in a layer's content stays refused, as does every other one.

## Alternatives Considered

- **Leaving the layers out of the materials.** Rejected. It is what the library did, and what the owner's creature would have lost.
- **Taking the level of the clouds from the reference's images.** Rejected. The rule of the task and of decision 433 §4: the patterns are written from public literature, and no pixel or statistic of those three images may enter the repository.
- **The generator only inside its certified domain.** Rejected. The AO maps the library binds are of 8 or 16 bits and of the set's own size only by chance; a refusal at export is worth less than a listed rule.
- **A Blur in texels.** Rejected. A material would lose half its halo between a 2048 preview and a 4096 delivery.
- **Blur in the content of a layer too.** Not done. A content stack starts from the layer's own source, has a coverage plane and runs per channel; the mask's path does not give it for free, and no material asks for it.

## Consequences

- Nothing already delivered changes. The new sources, effects and patterns are additions: the six grunges and the four masks of decision 433 keep their hashes and their texels, checked byte for byte on a 1024 px sphere, in UV and in Triplanar.
- A change to any of these rules that alters texels needs a new profile id, once a project was delivered with them (decision 433).
- A Blur evaluates the mask below it over the whole sheet before its first tile. It holds two bytes a texel for each blurred mask of a channel until that channel is done: 32 MB at 4096.
- When the grunge, generator or filter family becomes exact, its rule leaves the production list.
- **Added the same day, by the rule of item 1:** `cracks_leather` is answered by `crackle-net`, bright cracks between irregular cells at two scales. A material made from the first creature painted in UzPainter had three layers black without it. A fifth of the tile lies above 1/2, a choice made for the levels of that material. No image of the reference's was looked at.
- Evidence: `tests/python/test_production_paint.py` and `src/evaluator/PRODUCTION.md` §2.
