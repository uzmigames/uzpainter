# A surface format of our own for UzPainter and UzEngine

Study of 2026-12-31. Nothing was changed in any program and nothing was rendered.

**Answer: yes, there is something better than what we use, and it is not another PBR.** The light model stays. What changes is that
the texture sheet no longer has to hold the finest grain: small tiles shared by the whole game do, and UzPainter says where each lies.

| | Today | Recommended (B) |
|---|---|---|
| Finest grain | about 1 mm per texel, even at 4K [measured] | about 0.23 mm [estimate] |
| Abyssal Gnawer | 22.4 MB [measured] | 18.5 MB [estimate] |
| Abyssal Goatfiend, without glaive | 190.1 MB [measured] | 44.1 MB, with body and cloth at 2K [estimate] |
| Texture samples | 4 | 6 near, 3 far, +1 if it glows [estimate] |

- **ORM alpha holds how easily light passes through** (0 solid, 1 thin flesh). It is empty now and already paid for. An id does not
  work there: filtering and compression would mix the numbers.
- **Detail**: a small map with four weights, written from the regions and swatches the paint plan already has.
- **Free gains first**: a quarter of the memory is the emissive map, all black for cloth and hair; and the roughness far away can be
  corrected with information the mips throw away today.
- **What is missing**: the fine tiles. The present swatches are about as coarse as the base.
- **Path of Exile 2**: nothing found confirms how it does it.
- **First**: one creature, the Abyssal Gargoyle, in about four days, judged side by side near and far.

Only the owner can decide: whether 2K with detail may replace 4K; how close the camera of the game really comes; the weakest
graphics card; whether old creatures are exported again.

1. [What we have today](01-today.md)
2. [What others do](02-what-others-do.md)
3. [Proposal](03-proposal.md)
4. [First experiment](04-first-experiment.md)
5. [Result of the first experiment](05-experiment-result.md): the owner, choosing between unnamed pictures on 2026-12-31, took 2K with detail for the face at 0.5 m and today's 4K for the shoulder at 2 m
6. [Second round](06-second-round.md): 4K with detail on a large creature, 2K with detail on a small one, and a rule in millimetres per texel
7. [The format `uz/surface/1`](07-format.md): files, channels, tiles, and the graph that shows them in UzEngine without a change to the engine
8. [In the engine](08-in-the-engine.md): the Abyssal Gnawer drawn by UzEngine, today's 2K beside 1K with detail, and what the detail costs

## The rule (the owner, 2026-12-31)

| Piece | Sheet |
|---|---|
| Small creature | 1K with detail, instead of 2K |
| Large creature | 4K with detail |

It holds for the next pieces. A finished one changes only when the owner asks. Seen in the engine on the Gnawer: 5.8 MB of textures instead of 22.4 MB,
and about 0.005 ms more a frame from near on an RTX 4090. Weak: on the broad strand at the corner of the mouth the fibres lie slantwise
([muscle-one-angle.jpg](muscle-one-angle.jpg)).
