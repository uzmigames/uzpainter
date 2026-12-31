# The production profile (`uzp-production-1`)

Decisions 433 and 435. A project of this profile is painted, baked and exported from start to finish without
the reference program. Where a recording certifies an operation, the project uses that arithmetic
unchanged. Where none does, the exact profiles refuse; this one paints by a rule of UzPainter's own
and says so in the export receipt.

It is never the default, and it certifies nothing: an exact profile keeps refusing what it refused.

## 1. Using it

| Route | How |
|---|---|
| Native Python | `uzpainter_native.project.create(..., Settings(evaluator_profile="uzp-production-1"))`, `project.set_evaluator_profile(id)`; `project.evaluator_profiles()` lists the registered ids |
| A script written for the reference program | `UzPainter.exe run SCRIPT --evaluator-profile uzp-production-1`: every project the script creates gets the profile |
| A creature's own paint script (Assets3D) | `python -m adapters.assets3d paint paint.py ...` (`adapters/assets3d/MIGRATIONS.md` M15) |

Build with `zig build painter -Doptimize=ReleaseFast`: a Debug build paints the same bytes, but a
4096 px export did not finish in 20 minutes with one. Exports of a production project always run on
the CPU, in every route: its sources are computed there, for longer than one GPU request may last.

The project file stores the id (`versions.evaluator_profile`). OCIO projects keep the recorded uses only.

## 2. What it opens, and the rule for each

The rules live beside their code (`production_sources.h`, `production_patterns.h`,
`production_effects.h`, `src/bake/id_baker.h`, `src/bake/production_maps.h`, `src/export/virtual_maps.h`);
this table is the summary.

| Operation | Rule | Where the rule comes from |
|---|---|---|
| A bitmap of any size, depth (8 or 16 bits), scale or rotation | Bilinear up to one bitmap texel per set texel. Below that `BilinearHQ` takes nine taps on mip levels and `BilinearSharp` one tap at a LOD bias of -1.5 | the closest of the forms tried on the exports of one production asset |
| A bitmap on Height in the `Raw` or `Data` colour space | Read as [0, 1]; only `DataSigned`, the default, spreads over [-1, 1]. The exact profiles still read all three as signed, which no recording covers | measured, section 4 |
| `Triplanar` projection of a uniform colour, a bitmap or an own grunge | Three planes of the mesh's bounding box, one tile per longest side at scale 1, mixed by the vertex normal, hardness 0.8 when none is given | the six directions and the half-tile offsets are exact on that asset; the mix and the default hardness are the closest tried |
| Colour selection | 1 where the ID map is within `tolerance` of a colour (largest component), then a ramp of `(1 - hardness) tolerance`. The colours are decoded from sRGB before they meet the map's codes | the decode is measured; the ramp is a hypothesis, unused at the default hardness 1 |
| Smart masks `Dirt Cavities`, `Edges Uber`, `Occlusion Strong`, `Water Drips` | UzPainter's own recipes over the ambient occlusion and curvature maps. The first three are at version 2, which reads the maps as baked, so that their one-texel speckle breaks a wide transition; a project that names version 1 (`uzasset://production-mask/<id>@1`) keeps its texels | tuned until they select the same places on that asset, version 2 also until lightness and detail agree (section 4); the breakup is another grunge |
| Grunges `grunge_dirt_large`, `grunge_dust_small`, `grunge_humidity`, `grunge_leaks`, `veins`, `veiny` | UzPainter's own patterns `smear-dirt`, `fine-dust`, `fibre-damp`, `run-leaks`, `cell-veins`, `branch-veins` | written from scratch for the same purpose, with a similar value distribution; **another image** |
| Grunges `noise_clouds_1`, `noise_clouds_2`, `noise_clouds_3` | UzPainter's own patterns `drift-mottle` (broad, soft), `curdle-mottle` (ragged, detailed), `ridge-mottle` (contrasted, bright ridges). Values normally distributed about 1/2, deviation 0.13, 0.15 and 0.25 | written from scratch, nothing compared with the reference's; the distribution is chosen so that levels just above 1/2 select 32 to 40 % of the tile (decision 435); **another image** |
| Grunge `cracks_leather` | UzPainter's own pattern `crackle-net`: bright cracks between irregular cells about a tenth of the tile wide, finer ones in patches. A fifth of the tile lies above 1/2. Levels from 0.5 select the cracks; levels whose output runs from 1 to 0 select the cells | written from scratch, nothing compared with the reference's; the distribution is chosen for the levels of the materials that use it; **another image** |
| Generator `Ambient Occlusion` in a mask, with its eight parameters | The AO map, white where the surface is open; `global_invert` 1 selects the crevices. With only the inverts set, the certified values of `generator/occlusion@2`: the map's 16-bit code or its complement. A map of another size is resampled; balance, contrast and blur are rules of ours. No AO map: the export fails and asks for one | certified arithmetic where its domain allows, assumption elsewhere |
| Filter `Blur` in a mask, `intensity` 0 to 16 | A Gaussian of the mask below it, sigma `intensity` / 512 of the sheet (4 texels at 2048, 8 at 4096 for 1), wrapping at the borders. It runs over the sheet, not the surface: a wide one (4 on a 2048 test ball) shows the borders of the UV islands | assumption: the unit is ours |
| `Mesh` geometry masks, a Levels effect in a mask, a fill effect in a layer's content, the `RepeatHorizontally` and `RepeatVertically` wraps | The compositor's arithmetic for the recorded neighbours, applied to these | assumption |
| Bakes of `Position`, `WorldSpaceNormal`, `Curvature` and `Thickness`; `SubSampling` and `DilationWidth` on every map; the texels whose rays met nothing | The high point over the box, 0.5 n + 0.5 in scene axes, 0.5 flat with convex above, mean ray distance with thick bright, all in 16 bits; neutral values on the misses, counted and drawn in a picture (`src/bake/production_maps.h`, `docs/architecture/06-baking.md` §3.4, decision 434) | UzmiGames' own Toolbox operation `bake.maps`, compared in section 4 |
| A bake distance in centimetres above the reference program's range; a low mesh whose objects are turned or moved | Divided by the centimetres of one mesh unit; the tangent frame is carried into the scene with its object | the unit is the file's own; the frame is geometry |
| ID bake, `ColorSource` Material color | A texel holds `round(255 c)` of the high-poly material's diffuse colour; sub-samples average the rays that hit; `dilation` is as many passes of an 8-neighbour mean | measured, section 4 |
| A relative ray distance of a bake | A fraction of the box's longest side | measured, section 4 |
| Export of a mesh map, `id`, `world_space_normals` and `thickness` included | The bound image, as it is, islands and gutters included: `infinite` padding does not touch it | measured, section 4 |
| A square set of any size from 128 to 8192, and an export at another size than its set's (`sizeLog2`, larger or smaller) in any format | The set is evaluated at the size of the file, its UV islands and padding included. A mesh map of another size is resampled as a bitmap is, an ID map by its nearest texels, a Normal map flat where its bake wrote nothing. The relief keeps its slope: the `100 / W` and `800 / W` of the recorded sizes hold for the others | the scale is recorded from 256 to 4096; the rest is a rule of ours |
| The combined normal in the gutter, where the bound Normal map has code 0 in every component | A flat mesh there: the padded normal of the paint alone | measured, section 4 |
| The combined normal of a stack no layer gives relief to, on UV islands | The Height is flat, in the gutter too | assumption |
| A channel the project's template does not have | The value under its layers is the one recorded for the channel on the other templates (Opacity: 1). Legacy colour management only | the same on every template that has Opacity |
| A bitmap with no colour space on any other channel | sRGB on Emissive, Specular, Diffuse and every channel named `...Color`; `Data` elsewhere | assumption; `Data` is recorded for Opacity on another template |

A name `resource.search` does not know answers as it does in an exact project. What stays refused:
paint strokes, anchors, compare masks, `Triplanar` with a moved, turned or scaled box or a shape crop,
`Triplanar` images on the Normal channel (use Height), the other 3D projections, a generator or a filter
in a layer's content, and any smart material, smart mask, generator, filter or grunge outside the table. The nodes of a portable smart preset (decision 438) follow these same rules.

## 3. The receipt

`uncertified` lists `{node, name, what}` for every node of the exported sets that used a rule of
section 2. An own mask is named with its version, and with the one that has replaced it if there is
one; `UzPainter.exe update` brings a project to the current ones (`src/python/PAINT.md` §5). The
manifest's open items carry `kProductionNote` (`src/export/receipt.h`). A file whose receipt has the
list may be used in production; it is not parity evidence, and a certified production round of the
Assets3D adapter refuses it.

## 4. Measured closeness

The asset is a 4096 px creature with eleven root layers, accepted by the owner as the reference
program exported it. Its files, and every pixel derived from them, stay out of this repository; only
the numbers are here.

The asset's own paint script ran unchanged in its calls (`adapters/assets3d/MIGRATIONS.md` M15):
import, ID bake, eleven root layers with their masks, grunges and glows, save. Then the `export` verb
wrote the five maps. Everything ran on the CPU.

Values are 8-bit codes over the covered texels of six regions.

| Map | Against the accepted export |
|---|---|
| ID bake | 99.979 % of the covered texels identical; 1 744 differ, 21 of them by more than 32 codes |
| AO, and the AO channel of ORM | identical |
| Emissive | 98.2 % of the texels identical; the furnace region differs by 4.5 codes on average, the others are exact |
| Every map of the eyes (images and flat values only) | exact, to 0.00 codes on average |
| Normal | the relief correlates at 0.98 to 1.00 in every region; 0.6 to 4.0 codes of mean difference |
| Roughness | region means within 3.6 codes; mean difference 6 to 10 codes |
| BaseColor | region means within 4.4 codes; mean difference 0.1 to 9.6 codes; large-scale correlation 0.92 to 0.97 (0.77 in the blue of the darkest region); fine contrast 0.67 to 0.93 of the reference's |
| Five Cycles renders with the maps | structural similarity 0.965 to 0.984 on the creature; mean colour within 1.6 codes |

A second creature of the same pipeline checks that the rules are not fitted to the first alone: six
regions, 26 masks, an opacity channel for torn wings, a projection turned by 90 degrees. Nothing was tuned
on it. It met three refusals, all of the Opacity channel, which are now rows of section 2.

| Map | Second creature, covered texels |
|---|---|
| AO, the AO channel of ORM, Opacity | identical, gutters included |
| Emissive | 97.5 % of the texels identical; 0.2 codes of mean difference |
| Normal | 1.7 to 3.2 codes of mean difference, the same inside and outside the islands |
| Roughness | 8.0 codes of mean difference; the means differ by 0.3 |
| BaseColor | 4.4 to 7.0 codes of mean difference; the means differ by 1.8 to 3.3 |
| Five Cycles renders with the maps | structural similarity 0.971 to 0.995 on the creature; mean colour within 2 codes |

What differs is the breakup of the masks and the grunges: other images, by construction, so a texel
comparison of BaseColor and Roughness cannot be exact there. Fine contrast is the weakest point:
UzPainter's masks and grunges are softer than the reference's, most in the bone region.

Version 2 of `Occlusion Strong`, `Edges Uber` and `Dirt Cavities` answers that. Two creatures were painted twice with
nearly the same layers, once in each program, and the detail of the lightness L* measured as the RMS between two
Gaussian blurs. The finest band (0 to 1 texel) against the reference's:

| Region | Abyssal Cinder Tick, version 1 | version 2 | Abyssal Gnawer, version 1 | version 2 |
|---|---|---|---|---|
| Carapace | -15 % | +2 % | -37 % | -7 % |
| Skin | -22 % | +1 % | -33 % | -12 % |
| Muscle | -31 % | +4 % | -42 % | -7 % |
| Bone | -31 % | -8 % | | |
| Core | -50 % | -4 % | | |
| Gum | | | -38 % | -10 % |
| Lining | | | -49 % | -23 % |
| Tail ring | | | -22 % | -5 % |

The curves were fitted to windows of the Cinder Tick and checked on others; nothing was tuned on the Gnawer, whose
second paint has three corrections more (chin, gum, lining). Inside the shadow the masks of the reference never close: they
follow the speckle of the occlusion map at any depth and spare the ridges, which is what version 1 lost.
Left over: the finest roughness band is within 5 % on the Cinder Tick but for the bone (-40 %), and 5 to 26 % below on the
Gnawer (gum -44 %, lining -60 %); the copper patches of the carapace lie in other places, since the breakup is another grunge.

Outside the islands the reference holds two rules. A mesh map is written as it is bound (every texel past
the bake's own dilation equal). The combined normal there is the paint's alone, over a flat mesh: 79 % of
the texels within two codes, against a mean difference of 80 codes when the empty texels are decoded.

Two rules were found on the first asset. A Height bitmap tagged `Raw` read as signed gave slopes twice the
reference's (fit 0.51 to 0.53, correlation 0.99); read as [0, 1] the fit is 0.99 to 1.05. A selection
colour met the map only after the sRGB decode.

### The seven baked maps against the Toolbox (decision 434)

The same pair of the first asset, 57,680 low and 2,536,718 high triangles in metres, was baked at 4096
by UzPainter and by UzmiGames' own `bake.maps` with the same settings: 0.3 cm in front, 0.8 cm behind,
AO 64 rays of 8 cm, Curvature radius 0.5 cm with 8 probes, Thickness 16 rays of 5 cm. Values are 8-bit
codes over the covered texels both hit. UzPainter counted 2,881 misses of 8,931,580 texels, the Toolbox
2,878; 2,877 are the same ones.

| Map | Mean | 99th percentile | Correlation | What is left |
|---|---|---|---|---|
| Position | 0.0001 | 0.004 | 1.000 | rounding |
| WorldSpaceNormal | 0.003 | 0.02 | 1.000 | rounding |
| Curvature | 0.008 | 0.04 | 1.000 | rounding |
| ID | - | - | - | the regions agree on 99.999 % of the texels; the palettes differ, since UzPainter writes the material's own colour |
| Normal, tangent space per fragment | 0.003 | 0.02 | 1.000 | 410 of 8.8 million texels differ by more than one code |
| Normal, tangent space per vertex (the project's default) | 0.37 | 5.3 | 0.997 to 0.999 | the Toolbox computes the bitangent per fragment |
| AO | 9.2 | 36 | 0.976 | the noise of 64 rays drawn from two sequences: over blocks of 16 x 16 texels the mean is 1.2 and the correlation 0.999 |
| Thickness | 1.8 | 26 | 0.996 | the noise of 16 rays: over blocks of 16 x 16 texels 0.3 and 1.000 |

Two differences are by design. The Toolbox spreads its padding over the misses; UzPainter leaves them neutral.
The Toolbox's padding of the ID map takes the most common colour, UzPainter's the mean, so a colour
selection near an island's border should read the island, not its gutter.

The AO was also 0.3 codes darker with the stored default of `MinDistance`; with 1e-4 cm the bias is
0.04 codes.

A second pair, thin plates in a high of 5,236,429 triangles, shows what a short rear distance does: with
0.4 cm in front and behind, 73,675 of 10,277,851 texels miss; with 0.4 and 1.4 cm, 12,871; with the
0.6 and 1.4 cm the Toolbox was given, 7,300 against its 7,302 (7,299 the same).

| Pair, 4096, 32 hardware threads, release build | Rays | Whole bake | Peak memory |
|---|---|---|---|
| 2.5 million high, 58 thousand low, seven maps | 19 s | 53 s | 3.9 GB |
| 5.2 million high, 27 thousand low, seven maps | 27 s | 44 s | 4.2 GB |
| 5.1 million high, 115 thousand low, six maps (no ID: the colours of a GLB were not read yet) | 13 s | 24 s | 3.8 GB |

The rest of the bake is dilation, PNG encoding, hashing and publication.

### What an export costs

The five maps of two finished creatures (set and mesh maps of 4096), release build, no stored result
(`UZP_NO_CACHE=1`), measured on 2026-12-23 on 16 of 32 hardware threads (8192: on all). Other programs kept the machine 74 to 99 %
busy, so processor time is the figure to compare; the wall-clock times would be shorter on a free machine.

| Creature and size of the maps | Processor time before | Processor time | Time | Peak memory |
|---|---|---|---|---|
| Abyssal Cinder Tick (62 layers), 1024 | 338 s | 123 s | 38 s | 10 GB |
| Abyssal Cinder Tick, 2048 | 759 s | 180 s | 39 s | 11 GB |
| Abyssal Cinder Tick, 4096 | 1382 s | 294 s | 45 s | 9 GB |
| Abyssal Cinder Tick, 8192 | not measured | 1526 s | 170 s | 20 GB |
| Abyssal Broodling, 4096 | 1474 s | 336 s | 52 s | 10 GB |

"Before" is the evaluator that computed every layer over the whole sheet; it wrote the same bytes in the four cases
where both ran. The CPU evaluator takes at most half of the memory that is free
(`HostLimits`). The paint of a creature takes about a minute, one process a step through the adapter.
