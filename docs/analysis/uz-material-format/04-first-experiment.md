# 04. The first experiment

**Question:** does the Gargoyle at 2K with detail look better close by than at 4K without, and no worse from afar?

**Why the Abyssal Gargoyle:** one texture set of 4096, 89.5 MB [measured]; skin, membrane, horn, crust and flesh side by side; and a
paint plan that names the swatches of each region
(Assets3D, `Creatures/Demons/Abyssal Gargoyle/Docs/analysis/uzpainter-variation/Gargoyle_v3_plan.json`). [read]
Its folder is only read; the results go to a place the owner agrees to.

## Steps (working days are an estimate)

| Day | Step | Done when |
|---|---|---|
| 1 | Check three unknowns: is white thick or thin in our bake; can the material graph sample a texture at `uv * repeats` and add its slope on a skinned mesh; what does a border between DefaultLit and Subsurface look like | three answers, each with a picture or a line of code |
| 1-2 | Four tiles by hand at 512: skin pores, membrane veins, horn grain, crust | each tiles, mean 0.5, shown on a plane |
| 2 | Weights from the ID map and the plan with a one-shot script; 2K base out of the 4K masters; ORM alpha from Thickness | files cooked, sizes noted |
| 3 | A `.uzmat` graph by hand, no engine code if day 1 allows it; else a branch of the shader | it runs in the engine |
| 4 | Pictures and the numbers below | the page of comparison is ready |

Expected: 18.5 MB + 1.4 MB for its four tiles, against 89.5 MB. [estimate]

## How to judge

Same pose, light, camera and exposure. Three versions: **today 4K**, **2K without detail** (says what the detail alone brings),
**2K with detail**.

| View | Look for |
|---|---|
| Face, 0.5 m | pores, no visible repeat, no seam of the tile |
| Shoulder and wing, 2 m | flesh against plate, light through the membrane |
| Game camera, the distance the game really uses | no loss at all; no sparkle when it moves |
| Far, 20 m, moving | same brightness as today, no shimmer |

- The owner chooses between unnamed pictures, before seeing the megabytes.
- Numbers: memory of the textures; time of the G-buffer pass near and far on the owner's card and on the weakest card the game is
  meant for; error of the BC7 roughness with a filled alpha against today's.

## When the idea is dead

- At the game camera nobody can tell detail from no detail: then take **A only**, and think about 2K instead of 4K, which would be the
  real lesson.
- Seams or repeats stay visible after changing size and strength.
- "Today 4K" is preferred close by because painted lines are missed: B stays, at 4K, for heroes and bosses only.
- The pass gets dearer near by more than the owner accepts. That limit must be set **before** measuring.
