# 03. Proposal: the Uz surface format

All of this file is proposal; numbers in MB are arithmetic from block sizes [estimate], based on the measured sizes in 01.

## The textures (variant B, recommended)

| Texture | R | G | B | A | Compression | Size |
|---|---|---|---|---|---|---|
| `_albedo` | colour | | | opacity, if any | BC7 sRGB | base, 2K |
| `_normal` | X | Y | | | BC5 | base |
| `_orm` | occlusion | roughness, **with the normal lost in the mips** | metal | **light: how easily light passes through, 0 solid, 1 thin flesh** | BC7 | base |
| `_detail` | weight of detail 1 | 2 | 3 | 4 | BC7 | a quarter of the side |
| `_emissive` | colour | | | | BC7 sRGB | half the side, **only if something glows** |
| library tile, shared by the whole game | light and dark around 0.5 | normal Y | roughness around 0.5 | normal X | BC7 | 512 |

### Why the alpha of ORM holds light, and not something else

| Candidate | Verdict |
|---|---|
| **Light through (thin × flesh)** | **Chosen.** Most of what we make is flesh, wings, ears, gums. One material holds plates and flesh side by side, and the light must differ per texel. The engine already lights it, but from a texture of its own; here it is free. It is smooth, so it survives compression and mips. The bake makes Thickness; the plan knows which regions are flesh |
| Id of the detail | No. Between id 2 and id 7, filtering gives 3 to 6, which are other materials. BC7 is lossy and a mip of ids means nothing |
| Strength of the detail (as Unity) | Not needed: the four weights say it. Sum below 1 = less detail, 0 = none |
| Cavity | Occlusion is in R already; the fine part comes from the tile |
| Height | Useful for borders between layers and for relief, but creatures do not use it now; an extra BC4 when wanted |
| Wetness | Belongs to the moment (rain, blood), so to the game, not to a file |
| Anisotropy, cloth sheen | One value per material is enough so far; put it in the material |

**Trap:** all present ORM files have alpha 1, which would mean "all of it is thin flesh". The `.uzmat` must say
`"surface": "uz-1"`, and only then may the shader read alpha.

## The shared library

About 16 to 32 tiles: pores, hide, scales, leather, weave, fur, horn, bone, charred crust, scratched metal, rust. 512 texels over
about 12 cm are 0.23 mm each, **four times finer than the 1 mm of today**. 32 tiles take 11.2 MB, once for the game.
Each tile holds only what is finer than the base and has the mean 0.5, so far mips turn into "no change" by themselves.

**The tiles have to be made.** The present swatches are not fine enough: the Gargoyle's are 1254 pixels over 26 to 145 cm, so
most are near 1 mm per pixel, the same as the base. [measured, `Gargoyle_v3_plan.json` and its Swatches folder]

## No extra painting work

1. Each smart material and swatch gets one line, once: `"detail": {"tile": "hide_pores", "cm": 12, "strength": 1}`.
2. The paint plan names the swatches of each region, and the ID map says where the region lies. UzPainter gathers the tiles of a
   texture set and keeps the four that cover most; the report names those left out.
3. For each it writes a weight: the region, minus where unmasked layers cover the swatch (blood, mud). It scales that down to
   a quarter of the side, which gives soft borders.
4. ORM alpha = thinness from the Thickness bake, times the flesh flag of the region. Whether white is thick or thin in our bake
   must be checked first; the engine wants 1 = thin.
5. Repeats over the UV = size of the sheet in centimetres / `cm`, from areas of mesh and UV. It assumes an even scale of
   islands, and directional tiles (weave, scales) will turn at UV seams. The experiment must show if that is seen.

## Mips and streaming

- Roughness: in each mip, from the length of the averaged normal of the same texels. Curve from the Call of Duty notes (02).
  The engine's own filter stays; the two must not count the same thing twice, so judge them together.
- Tiles: roughness mips made the same way, so a detail that fades out leaves the surface duller and does not sparkle.
- Library and `_detail` stay in memory. Creatures hold every mip today anyway, so the gain does not depend on streaming.

## The shader

```hlsl
// 4 slots of 16 bytes = 64 of the 144 free bytes of the per-object constants
struct UzDetailSlot { uint tile; float repeats; uint strengths; /* tone, relief, rough, spare: 8 bits each */ uint spare; };

float3 color = Albedo.Sample(s, uv).rgb;                         // sample 1
float2 nXY   = Normal.Sample(s, uv).xy * 2 - 1;                  // sample 2
float4 orm   = Orm.Sample(s, uv);                                // sample 3
float2 slope = nXY / sqrt(max(1 - dot(nXY, nXY), 0.04));
float  share = 1 - smoothstep(fadeStart, fadeEnd, cameraDistance);
float2 dx = ddx(uv), dy = ddy(uv);                               // before any branch

[branch] if (share > 0) {
    float4 w = Weights.SampleGrad(s, uv, dx, dy) * share;        // sample 4
    uint2 top = TwoLargest(w);
    [loop] for (int k = 0; k < 2; ++k) {                         // samples 5 and 6
        float weight = w[top[k]];
        [branch] if (weight > 0.02) {
            UzDetailSlot d = slots[top[k]];
            Texture2D<float4> tile = ResourceDescriptorHeap[NonUniformResourceIndex(d.tile)];
            float4 t = tile.SampleGrad(s, uv * d.repeats, dx * d.repeats, dy * d.repeats);
            float2 xy = t.ag * 2 - 1;
            slope += xy / sqrt(max(1 - dot(xy, xy), 0.04)) * weight * Relief(d);
            color *= 1 + (t.r * 2 - 1) * weight * Tone(d);
            orm.g += (t.b * 2 - 1) * weight * Rough(d);
        }
    }
}
float3 N = normalize(vN + T * slope.x + B * slope.y);            // slopes add up; signs as the engine's normal has them
float3 through = isUz1 ? orm.a * fleshColor : 0;                 // no thickness map any more
// to settle: one material needs both DefaultLit and Subsurface pixels. The G-buffer carries the model per pixel;
// the look of the border between them has not been checked.
```

Cost near: **6 samples** (4 where one detail lies). Far: **3**. Emissive adds 1 if it exists. Today: 4 always; skin 6 to 7.

## Three variants

| | Today | A. Small step | **B. Uz surface** | C. Made of layers |
|---|---|---|---|---|
| What | | No black emissive, glow at half size, roughness from lost normals, light in ORM alpha | A + weights + library; base of 2K where it was 4K | Colour and ORM at 1K; most of the look comes from 3 or 4 library materials with colour |
| Close up | 1 mm | as today, better flesh | **about 0.23 mm** of grain | finest, but unique painting gets coarser |
| 2K set, no glow / glow | 22.4 / 22.4 MB | 16.8 / 18.2 | **17.1 / 18.5** | 8.7 / 10.1 |
| 4K set, no glow / glow | 89.5 / 89.5 MB | 67.1 / 72.7 | 68.5 / 74.1 | 35.0 / 40.5 |
| Gnawer | 22.4 MB | 18.2 | **18.5** (-17 %) | 10.1 |
| Goatfiend without glaive | 190.1 MB | 148.2 | **44.1** (-77 %, body and cloth at 2K) | 27.3 (at 2K) |
| Samples near / far | 4 / 4 | 3 (+1 if glow) | **6 / 3** (+1 if glow) | about 10 to 16 / 3 |
| Work in UzPainter | | small: cook, material, preset | medium: weights, tiles, preview of the same shader | large: paints become recipes |
| Work in UzEngine | | small: no emissive, alpha, version | medium: one shader branch, constants, `.uzmat` fields | large |
| Risk | | low | medium: seams, repeats seen, 2K losing painted detail | high: the look changes, all assets redone |

B at 2K gives up unique detail between 1 and 2 mm on assets that are 4K now (crisp painted lines, scars). The tile replaces grain, not
drawing. If the experiment shows that this hurts, B at 4K costs what A costs and still gains the grain.

## Recommendation: B, with A as its first half

A is useful alone, has little risk and is needed by B. C is not worth it for creatures whose value is their painting.

## What is lost, and other programs

- Finished assets keep working: without `"surface": "uz-1"` nothing changes. To gain, they are exported again from their project;
  those without a UzPainter project get only the part of A that needs no painting (emissive, roughness mips).
- glTF, Unreal and the plain maps are written from the same project by their own presets, as today, and stay at 4K. They do
  not show the library detail. Unreal could, with its own material and exported tiles: extra work, only on demand.
- The master pictures stay 4K, so a change of mind costs a new export and no painting.
- UzPainter's view must run the same detail code, or artists judge something else than the game shows.
