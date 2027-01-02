# Finished pieces, seen in UzEngine

`tools/consumers/uzengine_show.py` writes a small project, runs `uzengine.exe` hidden and gives back its picture. UzEngine and Assets3D are
only read; the engine writes its log and its shader cache beside its own exe.

## How to run

From the root of this repository, with it in PYTHONPATH and no other program on the GPU:

```
python -m tools.consumers.uzengine_show --piece body.glb Body.uzmat --out <new folder> --camera 300,0,120 --look 0,0,100
python docs/analysis/uzengine-check/glutton.py <new folder>     writes glutton.jpg
python docs/analysis/eyes/eye_engine.py <new folder>            writes ../eyes/glutton-engine.jpg (PYTHONPATH as in its first lines)
```

Send a GLB with one mesh, or a finished `.uzmesh`. In the engine it faces +X, in centimetres, Z up. Other brightness:
`options=("--cvar", "r.AutoExposure.Bias=0")` of `show()`.

## What was seen on 2026-12-31

- [glutton.jpg](glutton.jpg): `look` of UzPainter beside the engine, the same camera, the delivered set `Final/uzengine/Body.uzmat`. Shape, paint,
  metal and glow agree. The engine has a sun and shadows, so its folds are deeper, its skin warmer and wetter, its iron darker.
- [glutton-engine.jpg](../eyes/glutton-engine.jpg): today's eyes above the new ones. Iris, vessels, dark middle, highlight and both looks agree with
  `glutton-fitted.jpg`. Weaker: the knob is darker and has a hard rim, and the wet edge has no shine.
- That eye picture hides two faults of the engine (first two rows below). A Glutton put into the engine as it is shows them.

## Gaps

| What | Belongs to | Seen or read |
|---|---|---|
| The pupil breaks into a second ring where the mesh of the eye has a ring | UzEngine, `ResolveEye`; more rings in `eye.fit` of UzToolbox make it smaller | Seen; gone with the ball cut finer |
| Line of black dots in an iris that looks along the world's X | UzEngine, `UnpackShadingUnorm3x8` | Seen; gone with the scene turned by 50 degrees; the cause is read, the cure not tried |
| Translucent slots ignore their graph, have no highlight and no shadow | UzEngine, `translucent_ps.hlsl` | Seen and read |
| `.uzmesh` has no vertex colour, so the shade of the lids is lost | UzEngine (format, `uzmesh.exe`), then the cook of UzToolbox | Read |
| The fine relief is upside down in every finished creature (18 of 18 `.uzmesh`), see below | UzToolbox, `generate_engine_tangents` in `src/delivery.cpp` | Seen and measured |
| Only the first mesh of an FBX is taken | UzEngine, `uzmesh.exe` | Read |
| The rotation an FBX gives its model is ignored: the Glutton lies on its back | UzEngine, `uzmesh.exe` | Seen |
| An OBJ comes out with left and right changed, and black | UzEngine, `uzmesh.exe` | Seen; the cause of the black is not known |

How the relief was measured: the engine's picture of the normals of the face (`--view-mode=worldnormal`) against those computed from the GLB and
`T_AbyssalGlutton_Body_Normal.png` read with green up, fine detail only. The GLB through `uzmesh.exe` agrees with green up (correlation of the up
axis 0.52, 0.10 with green down); the `.uzmesh` of the Toolbox agrees with green down (0.49, 0.09 with green up). The same four textures in both.

## The relief that is upside down

[relief.jpg](relief.jpg): the delivered `SKM_AbyssalGlutton.uzmesh` and the same file with only the sign of its tangents turned, same textures and light.

- UzEngine shades with B = cross(N, T) * w, and `cook-uzengine` writes green down, so B must run down the picture. In a mesh made by `uzmesh.exe` it does.
- UzToolbox mirrors the model into the axes of the engine and keeps the order of the corners. MikkTSpace gives the sign for a model that is not
  mirrored, so B runs up in the picture. Its preview (`cook_preview.cpp`) corrects the sign; the delivery does not.
- `python -m tools.consumers.uzmesh_green <mesh.uzmesh>` says it: `up` for all 18 creatures, `mixed` for the three plants looked at (two-sided cards).
- Corrected in UzToolbox on 2026-12-31 (`0847d6a`): the sign now comes from the dot of cross(N, T) with the direction of v, for each corner, as
  `uzmesh.exe` does. The finished meshes have to be cooked again; the textures stay. The owner said yes for the 18 creatures.
- Plants: [relief-tree.jpg](relief-tree.jpg), the apple tree with the sign corrected in a copy. The bark has the same fault. Of the leaves, two-sided
  cards, half the corners were right already, and the crown looks almost the same.
- **Closed on 2027-01-01.** Assets3D cooked the finished meshes again, the plants too. All 216 `.uzmesh` in its `Final` folders read `down`, and
  [relief-delivered.jpg](relief-delivered.jpg) shows the belly of the delivered Glutton in the engine with the former mesh and with the one of now.
- Seen through the plain `mesh` component. The skinning shader (`gpu_skinning_cs.hlsl`) hands the sign on as it is, so animated creatures have it too [read].
