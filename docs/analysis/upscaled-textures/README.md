# 4K textures from 2K by enlarging

Task `phase8_upscaled-textures`. The question of the owner, 2027-01-02: would the upscaling of FSR or DLSS give 4K and 8K textures faster?

**Answer: faster, but it is a 2K texture in a 4K file.** The edges look sharper; what 2K does not hold does not come back. The time of a
paint at 4K goes into work on the processor, and that is where it can be shortened without a loss.

## Where the time goes

Trousers in chain mail, `UzPainter.exe paint` with `--maps`, in seconds. Each size was run once or twice, while other programs kept the
processor about 90 % busy, so the shares say more than the totals.

| Step | 1K | 2K | 4K | 8K |
|---|---|---|---|---|
| Read the plan, make the project, save it | 5.2 | 6.2 | 6.3 | 8.5 |
| Lay the stamps | 0.8 | 2.1 | 4.2 | 13.3 |
| Compute `BaseColor` | 1.9 | 1.2 | 8.0 | 23.2 |
| Compute `Normal` | 3.3 | 6.8 | 15.1 | 44.0 |
| Compute the other three | 2.7 | 1.4 | 6.1 | 17.3 |
| Wait for the PNG encoding | 0.6 | 2.4 | 8.6 | 26.0 |
| Check and copy the files | 0.5 | 2.4 | 1.8 | 4.2 |
| **Whole run** | **15.1** | **22.7** | **50.4** | **136.7** |

- A paint computes its maps on the processor, not on the graphics card (decision 433).
- `Normal` of a set with a baked normal map is computed three times: whole, the height alone and the channel alone
  (`src/export/virtual_maps.cpp`), which has since changed: see below.
- A bake at 4K is not where the pixels cost: in the reports of Assets3D it takes 7 to 66 s, and reading the high mesh is often the
  longest step (Voragem: 22 of 40 s, and up to 59 of 66 s).

## What enlarging gives

`compare.py`, the part of 1024 texels with the most in it. The creature is the delivered Abyssal Broodback, halved by the mean of four
texels; the chain mail is painted at both sizes. Distance to the true 4K: degrees for `Normal`, steps of 8 bits for the others.

| | 2K as the card shows it | Cubic | Lanczos | FSR 1 |
|---|---|---|---|---|
| Creature, `BaseColor` | 4.9 | 4.5 | 4.5 | 5.0 |
| Creature, `Normal` | 9.5 | 8.9 | 8.9 | 8.9 |
| Creature, `ORM` | 2.2 | 2.1 | 2.1 | 2.2 |
| Chain mail, `BaseColor` | 29.8 | 29.8 | 30.2 | 29.5 |
| Chain mail, `Normal` | 19.8 | 19.2 | 19.0 | 19.5 |
| Chain mail, `ORM` | 34.9 | 34.2 | 34.5 | 33.5 |

![Chain mail](mail.jpg)

![The Abyssal Broodback](creature.jpg)

- FSR 1 draws harder edges with a pale rim beside them, and comes no nearer to the true 4K than the 2K texture does.
- Fine relief (fibres, wire) is what suffers most, and it is why one wants 4K.
- The file costs the memory of 4K on the card and shows what 2K shows.

## FSR and DLSS themselves

- **FSR 1** enlarges one picture, so it can be used on a texture. MIT licence, by the header of its source (`ffx_fsr1.h`).
- **FSR 2, 3 and DLSS** build a picture from many frames that are shifted by parts of a pixel, and ask for motion vectors and depth. A
  texture has one frame. To give them more, the paint would be computed several times at 2K, which is the work of 4K again. Not tried.
  Sources: [FSR](https://gpuopen.com/manuals/fsr_sdk/techniques/super-resolution-temporal/),
  [DLSS guide](https://raw.githubusercontent.com/NVIDIA/DLSS/main/doc/DLSS_Programming_Guide_Release.pdf).
- Networks that enlarge textures invent the detail. In a normal map it would not be that of the model. Not tried.

## What was done, and the graphics card

`Normal` is computed once since `739a9b18`, the same bytes in 30 maps. It saves less than the step promised: 109 s of processor time
instead of 113, because most of the three rounds came from the cache. In a quieter hour the same 4K paint took 27 to 34 s.

A trial gave the layers of a paint to the card through the tile store that exports of exact projects use (`GpuTileStore`), an RTX 4090
that other programs kept 96 to 100 % busy:

| Chain mail, whole run | Processor | Card |
|---|---|---|
| 1K | 11.5 s | 9.9 s |
| 4K | 26.6 s | 38.7 s |

- On a card that others use it is slower at 4K: the normal's tiles took 6.0 s there and 2.2 s on the processor. A free card was not measured.
- Of the 27 s, about 11 are layers that the card could take. Without them the run would still take about 16: stamps, reading, PNG encoding
  and files stay on the processor.
- Four maps were equal to those of the processor in both sizes. `Normal` came out black without an error, before and after `739a9b18`; in
  one of three runs at 1K `ORM` differed in 1.4 % of its values. The cause (task `phase8d_normal-black-on-the-card`): a one-pass export
  released tiles of the height while operations that read them were still queued. With the correction all five maps are the same bytes,
  in three runs at 1K and one at 4K. That 4K run took 28.3 s on the card and 38.6 s on the processor, one run each on a busy computer.

## What to do

1. Paints stay on the processor.
2. `paint --size 1024` while one tries things, 4K at the end.
3. 2K with the fine detail of `src/detail/DETAIL.md`, which the owner preferred to plain 4K from half a metre on the Gargoyle's face
   (2026-12-31).
