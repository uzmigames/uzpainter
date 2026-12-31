# 02. What others do

How far each source was read: **P** the page itself was read (through a reader that answers questions about it); **S** only the
extracts that a search returned, so check the document before building on it; **N** nothing found that confirms it.

| Who | What they do | Read | Address |
|---|---|---|---|
| Unity HDRP | Mask map: R metal, G occlusion, **B detail mask**, A smoothness. One detail map: R grey colour, G normal Y, B smoothness, A normal X. So one detail costs one sample | P | https://docs.unity3d.com/Packages/com.unity.render-pipelines.high-definition@17.0/manual/Mask-Map-and-Detail-Map.html |
| Unreal, ORM | The packing we use as well (R occlusion, G roughness, B metal). A custom of its users as far as this study knows; no Epic page was read that fixes it | N | |
| Unreal, Substrate | A material is a graph of "slabs of matter" that are mixed and stacked, simplified for weaker machines. Its older layers mix parameters only. This is about shading, not about how textures are packed | S | https://dev.epicgames.com/documentation/unreal-engine/overview-of-substrate-materials-in-unreal-engine |
| The Order: 1886 | Scanned colour and normal maps used as a **detail layer** in the material; layers put together offline, up to 4 layers at run time for the world | S | https://blog.selfshadow.com/publications/s2013-shading-course/rad/s2013_pbs_rad_notes.pdf and https://history.siggraph.org/wp-content/uploads/2022/10/2015-Talks-Phail-Liff_Crafting-Victorian-London-The-Environment-Art-and-Material-Pipelines-of-The-Order-1886.pdf |
| Gears of War 4 | Layers are baked flat for speed, but a **detail normal can stay live "so the texel density is not lost on cook"** | S | https://history.siggraph.org/wp-content/uploads/2022/09/2017-Talks-Penty_Gears-of-War-4-Creating-a-Layered-Material-System-for-60fps.pdf |
| Destiny | Shader variants that take other detail textures for each palette; the same machinery serves the colouring of gear. A forum summary, not Bungie, says a dye holds colour, detail maps and shine for armour, cloth and suit | S | https://advances.realtimerendering.com/destiny/gdc_2017/index.html |
| Call of Duty: WWII | Gloss made from the average length of the normal in each mip, so that far away a rough relief stays dull; the gloss of detail maps joined in | S | https://realtimerendering.com/advances/s2018/MaterialAdvancesInWWII-course_notes.pdf |
| Uncharted 4 | Talks on its technical art and on its characters exist; what they say on detail maps was not read | N | https://www.advances.realtimerendering.com/other/2016/naughty_dog/NaughtyDog_TechArt_Final.pdf |
| The Last of Us, God of War, Horizon | Nothing found in this study's searches on their detail layers | N | |

## Path of Exile 2: not confirmed

The idea that it mixes normals with other layers for detail is **not confirmed by anything found**. The studio's rendering talk
(ExileCon 2023) is announced without a word on layers, detail textures or packing
(https://devtrackers.gg/pathofexile/p/e45d8539-rendering-path-of-exile-2, P). An article on its materials shows how an artist made
them, not how the game mixes them (https://80.lv/articles/a-look-at-materials-created-for-path-of-exile-2, P). The recording of the
talk was not watched. What the owner saw may well be a detail layer, a common technique, but that is a guess.

## Techniques

| Technique | What it says | Read | Address |
|---|---|---|---|
| Reoriented Normal Mapping | Turns the detail normal to follow the base normal, so both keep their strength. 8 instructions against 5 for the cheapest blend (old shader model) | P | https://blog.selfshadow.com/publications/blending-in-detail/ |
| Adding slopes | What UzEngine does already, after Mikkelsen 2020 (`surface_detail.hlsli:87-91`). It allows weights between layers, which plain normals do not. **We keep this**; a second method would gain nothing we can point to | read in code | |
| BC1 / BC4 / BC5 / BC7 | 8 / 8 / 16 / 16 bytes per block of 4x4: 0.5 / 0.5 / 1 / 1 byte per texel. BC4 one channel, BC5 two of 8 bits, BC7 three or four of 4 to 7 bits | P | https://learn.microsoft.com/en-us/windows/win32/direct3d11/texture-block-compression-in-direct3d-11 |
| Toksvig, LEAN | Known methods for the same trouble as the Call of Duty one. Not opened here | N | |
| Neural compression (NVIDIA RTXNTC) | Beta 0.10.1. Its example: a 2K material of 12 MB in about 2.5 MB when unpacked in the shader. That needs recent cards to be fast, gives one unfiltered texel at a time, and its DirectX 12 way is for tests only. It can also unpack to BC while loading: smaller on disk, **nothing saved in video memory** | P | https://github.com/NVIDIA-RTX/RTXNTC |

## What follows for us

1. A detail layer over a unique base is well trodden ground; nobody's channel order is magic. What would be ours is that
   **the painting program writes the layer by itself**, from regions it already knows.
2. One detail should cost one texture sample.
3. Gloss from the lost normal length costs no memory and no sample. We throw that information away today.
4. Neural compression: wait. A packed format of ours does not block it; it could later replace the BC blocks.
