# Proposal: phase7a_alpha-at-a-point

## Why
The owner, in the window of UzMesh on 2027-01-02, as that session passed it on: "eu nao sei c o uzpainter ja ta com suporte a alphas, splines, stamps, pra fazer detalhamento de pintura, da um confere la c nao tiver abre ele no next e manda a sessao dele criar as tasks". Checked in the code of d427377d: only the marks of a paint plan (PAINT.md section 9) lay a picture at a point, in a format of their own made for skin (_colour, _skin, _relief), and all of them become one layer above the paint. A common grey picture of heights cannot be used that way. NOT to be started before the owner says so in the window of UzPainter.

## What Changes
A grey PNG of 8 or 16 bits with its true size in millimetres is laid at a point of the model and used like any mask or relief of a paint plan. Recommended way: it is a new kind of mask and of relief inside the layers that exist (fill, swatch, relief, image), not a second sort of mark. Then colour, roughness, metal, emissive, the region, the order and `--only` work as for every other layer, without the picture of the paint below that Marks needs. The placing is the code of src/surface/marks: size, turn, up, mirror, and no break at the cuts of the UV. The marks of today stay as they are, byte for byte.

## Impact
- Affected specs: none
- Affected code: src/surface/marks.*, src/python/paint_plan.cpp
- Breaking change: NO
- User benefit: Any grey picture of heights becomes detail on a model: a rivet, a dent, an ornament
