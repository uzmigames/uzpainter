# The eye shader: what UzEngine is asked for

The owner approved the look on 2026-12-31, on the real mesh of a test Glutton ([glutton-fitted.jpg](glutton-fitted.jpg)), and asked for this
shader. A finished model takes the new eyes only after the owner has seen the Glutton run in the engine.

The prototype is the reference for the look: classes `Look`, `Film` and `Flesh` in [eye_pieces.py](eye_pieces.py), drawn by
[eye_fitted.py](eye_fitted.py). It began from `eye.hlsli` of the catalogue in UzToolbox. How the engine gets there is the engine's own matter.

## What comes in

| Input | From | Holds |
|---|---|---|
| Ball, slot `Eye_<Creature>` | `eye.fit` of UzToolbox (`docs/eye-fit.md` there) | Sphere with the cornea standing out. The pupil is at UV (0.5, 0.5), the edge of the iris at `share / 2` from it. The second eye has its UV turned by half a turn |
| Wet edge, slot `Eye_<Creature>_Edge` | `eye.fit`, levels 0 and 1 | U is 0 at the lid and 1 at the ball, V runs round. No maps, one colour |
| Knob of flesh, slot `Eye_<Creature>_Knob` | `eye.fit`, levels 0 and 1 | UV (0.5, 0.5) in its middle, it ends 0.24 from there. No maps, one colour |
| Vertex colour, red | `eye.fit` | Shade of the lids on the ball: 1 is open, white on the rest of the head |
| `_BaseColor` | `UzPainter.exe eye` (`src/eyes/EYES.md`) | Colour, sRGB |
| `_Normal` | the same | Green up |
| `_ORM` | the same | Red occlusion, green roughness, **blue height, not metallic**: an eye has no metal |
| `_Emissive` | the same, only for eyes that glow | Iris, and a third of it for the vessels |

Numbers per kind of eye: `share` (part of the picture that the iris takes) and `iris` (its half width, in radii of the ball). They stand in
`<name>_eye-report.json`. Glutton: 0.52 and 0.37.

## What it has to do

1. **Bend the view in the cornea.** Refraction with 1 / 1.376 on the surface normal, then a step down to the iris, which lies as a bowl
   behind it: depth `0.40 * sqrt(1 - r²) + 0.05` in half widths of the iris, r from its middle. Only inside the iris.
2. **Light the iris as a bowl**, not as the ball: the side away from the lamp gathers the light.
3. **Let tall strands stand up**: the height shifts the place that is read, and two reads toward the lamp give a small shadow.
4. **White of the eye**: soft light that goes round (red furthest), its relief from the normal map.
5. **Wet surface**: one smooth layer over all, roughness about 0.05 over the iris, with the highlight of the lamp and the mirrored room.
6. **Shade of the lids**: multiply the light, the highlight and the mirror with the vertex colour. It belongs to the lids: when the eye turns,
   the shade stays with the head. The Glutton has no eye bone, so there it can be read as it is.
7. **Wet edge**: flesh at the lid that fades to clear water at the ball, with its own highlight. It is drawn over the ball, blended.
8. **Knob**: wet flesh that melts into the white at its rim, blended.
9. **Glow**, when there is an `_Emissive`.

Far away (levels 2 and 3 have the ball alone) steps 1 and 3 can go.

## What works already, seen on 2026-12-31

Seen in the engine: [glutton-engine.jpg](glutton-engine.jpg), made by [eye_engine.py](eye_engine.py). "File" is what a `.uzmat` with
`shadingModel: "Eye"` and the numbers `eyeSpan`, `eyeIrisRadius`, `eyeIrisDepth` (centimetres) gives today.

| Point | By the file | Needs engine code |
|---|---|---|
| 1 Bend the view | Yes | `ResolveEye` (`gbuffer_ps.hlsl`) takes the axis from the flat triangle and the normal from the smooth one: on the real ball the pupil breaks into a second ring at each ring of the mesh. The picture has the front of the ball cut 8 times finer to hide it |
| 2 Iris as a bowl | Yes | `UnpackShadingUnorm3x8` (`shading_model_packing.hlsli`) adds 0.5 to a number above 2^23, which rounds up: a byte of 255 spills into the next one. Line of black dots in the iris when the eye looks along the world's X. `uint(packed)` without the 0.5 is our proposal, not tried. The picture hides it: the scene stands turned by 50 degrees |
| 3 Tall strands | No | The height in the blue of `_ORM` is not read |
| 4 White | Yes | - |
| 5 Wet surface | Yes | The roughness of the wet layer is fixed at 0.12 for the mirrored sky; asked was 0.05 |
| 6 Shade of the lids | In part: one texture per eye, multiplied into colour and occlusion | `.uzmesh` has no vertex colour, and the highlight is not shaded |
| 7 Wet edge | In part: it fades, in one flat colour | A translucent slot is drawn without its graph: only a texture straight at the base colour and its alpha count. No highlight, no shadow; our colour is darkened by hand (0.55) |
| 8 Knob | In part: cut (`Masked`), wet, with a hard rim | To melt into the white it needs what the edge needs |
| 9 Glow | Not tried: the Glutton's eyes do not glow | Not known |

The cost is not measured.

## To try it with

`G:/UzmiGames/Assets3D/Toolbox/out/merge/glutton-eyes`: four levels `SKM_AbyssalGlutton_EyeTest*.fbx`, the three maps `Eye_Glutton_*.png`, both
reports and the manifest. The other materials are those of the finished Glutton. It is a build folder: copy what is needed, or make it again
with the manifest. The Goatfiend (slit pupil, glow) and the Llama (level pupil) have settings in `assets/eyes`, and no fitted mesh yet.

## Done when

- The Glutton stands in the engine with these eyes, close, three-quarter and at 2 m, beside `glutton-fitted.jpg`, and the owner has seen it.
- The cost is measured: time of the shader with the eye filling the screen, and at 2 m.
