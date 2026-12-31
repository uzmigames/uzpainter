# 01. What we have today

Marks used in all files: **[read]** in the code, with file and line; **[measured]** on files of the catalogue on 2026-12-31;
**[sourced]** a public address; **[estimate]** arithmetic or judgement, not proven. 1 MB = 1,000,000 bytes.
Paths starting with `runtime/` are in UzEngine, the others in UzPainter unless they say so.

## What UzPainter writes for UzEngine

| Texture | Channels | Compression | Mips | Where |
|---|---|---|---|---|
| albedo | RGB colour, A opacity (only when painted) | BC7, sRGB | masked colour | `assets/export-presets/uzengine.json`, block `uzengine.textures` [read] |
| normal | X and Y, green down (DirectX); Z is worked out in the shader | BC5 | averaged and made unit length again at each level, `src/export/mips.h:18` | same [read] |
| orm | R occlusion, G roughness, B metal, **A always 1** | BC7 | plain average | `src/export/cook_uzengine.cpp:302` fills alpha with 65535 [read] |
| emissive | RGB | BC7, sRGB | colour | same preset [read] |
| height, specularweight | one channel, optional | BC4 | plain average | same preset [read] |

- **The alpha of ORM is empty, and we pay for it already**: BC7 costs 16 bytes per block with or without alpha.
- **The emissive map is compulsory.** When nothing glows, the cook makes a black one of full size
  (`cook_uzengine.cpp:311-318`), and the material writer refuses a material without it (`src/export/uzmat_writer.cpp`,
  `WriteUzMaterial`, the loop over albedo, normal, orm, emissive). [read]
- **Something is thrown away in the mips.** When normals are averaged, the vector gets shorter where the surface is rough;
  its length is reset to 1 and the information is not passed to the roughness (`mips.h:18`). [read]
- The `.uzmat` is a small graph: four texture samples into one PBR output, `DefaultLit` (`uzmat_writer.cpp`). [read]

What is already made and not delivered: the bake gives Normal, AO, WorldSpaceNormal, Position, Curvature, Thickness and ID
(`src/bake/BAKE.md`, table of §1). The paint plan says, for each colour of the ID map, which material sample ("swatch") lies
there, how many centimetres one tile covers (`tile_cm`) and its turn (`rot`) (`src/python/PAINT.md`, §1 and §2). [read]
**So the plan already holds all that a detail layer needs to know.**

## What UzEngine reads and shades

- Fixed surface shader: albedo, one ORM read, normal with Z worked out, emissive; optional opacity
  (`runtime/shaders/runtime/gbuffer/gbuffer_ps.hlsl:315-343`, `:381-393`, `:468-471`). ORM alpha is not read (`:343`, `.rgb`). [read]
- Roughness is widened where the normal turns inside a pixel (`gbuffer_ps.hlsl:451-460`,
  `common/specular_antialiasing.hlsli`). That sees neighbouring pixels, not what the mips have already averaged away. [read]
- **A detail layer exists**, for things that stand still: `surface_detail.hlsli`. Three tiling maps, up to two projections in
  the axes of the world, fades from 12 to 40 m. The engine's own text says it "is fixed to the world, so on things that move
  it would swim" (UzEngine `docs/engine/12-rendering/42-surface-detail.md`). Creatures cannot use it as it is. [read]
- **A skin layer exists**: a repeating fine normal in the UV, plus a `parts` map (R pore cavity, G shine, B where the fine relief
  lies, A light under the skin) (`gbuffer_ps.hlsl:410-433`, `runtime/engine/renderer/material/skin_profile.h`,
  `SkinSurface`). It works on moving bodies, but for one skin per material and at two more textures. [read]
- **Layers exist** in the material graph: surfaces by UV or projected, blended by a mask and by height
  (`material/surface_layers.hlsli:171`, `:184`; `runtime/engine/material/compiler/hlsl_surface_nodes.cpp:81-85`). [read]
- Light through thin flesh needs a thickness map of its own today, 0 thick, 1 thin
  (`runtime/engine/renderer/material/shading_model_params.h:36-38`, `gbuffer_ps.hlsl:551-556`). [read]
- Ground has layers with the same detail (`terrain/ground_surface.hlsli:301`). [read]

## Limits

| Limit | Value | Where |
|---|---|---|
| Textures visible to shaders (DX12) | 1,000,000 descriptors | `runtime/engine/rhi/dx12/dx12_device.h:49` [read] |
| Root constants | 24 values; root signature uses 33 of 64 | `runtime/engine/rhi/dx12/dx12_pso_creation.cpp:187` [read] |
| Per-object constants | 512 bytes, of which **144 are free**; a detail already has 48 | `runtime/engine/renderer/core/params/gbuffer_per_object_params.h`, layout table [read] |
| Pixel data for the shading model | 24 bits | `material/shading_model_packing.hlsli` [read] |

Textures and descriptors are no obstacle. A new detail block fits in the free 144 bytes without touching the root signature.

**Streaming:** it exists, is off by default (`runtime/engine/renderer/scene/scene_texture_streaming.cpp:22`), and by design
skinned meshes ask for every mip (UzEngine `docs/analysis/texture-streaming/01-design.md`, "Who asks for every mip"). [read]
**A creature in memory therefore costs its whole texture, near or far.** That makes size on the card matter more here than in
engines that stream characters.

## What two finished creatures cost [measured]

Sizes of the `.uztexture` files in `Final/uzengine` of the Assets3D catalogue. They hold the blocks as the card takes them, with
all mips, so disk and video memory are the same to within a few hundred bytes of header (not read back from a running engine).

| Creature | Texture set | Size | Each map | Set (4 maps) | Of that, emissive |
|---|---|---|---|---|---|
| Abyssal Gnawer | Body | 2048 | 5.59 MB | **22.4 MB** | 5.59 MB |
| Abyssal Goatfiend | Body | 4096 | 22.37 MB | 89.5 MB | 22.37 MB |
| | Cloth | 4096 | 22.37 MB | 89.5 MB | 22.37 MB, all black |
| | Hair | 2.80 MB a map | 2.80 MB | 11.2 MB | 2.80 MB, all black |
| | **total** | | | **190.1 MB** | 47.5 MB |
| | with its glaive (2048) | | | 212.5 MB | 53.1 MB |

- One quarter of the memory is emissive. It is lit on **0.80 %** of the Gnawer's sheet and **0.13 %** of the Goatfiend's body.
  Cloth and Hair have no emissive picture at all in `Final`: 25.2 MB of pure black. [measured; that the two are the cook's
  black default is read from the missing source picture, the blocks were not decoded]
- Sharpness, from the area of the mesh and of its UV: Gnawer 1031 texels per metre at 2048, so **about 1 mm per texel**;
  Goatfiend body 940 per metre at 4096, also about 1 mm; cloth 1458 per metre at 4096. [measured]
- A pore, a thread or a fine scratch is smaller than 1 mm. **Neither creature can hold one, not even the one with 190 MB.**
  Doubling the sheet halves the texel and costs four times the memory. That is the case for a shared detail layer.
