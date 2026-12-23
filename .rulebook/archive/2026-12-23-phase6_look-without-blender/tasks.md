## 1. Implementation
- [x] 1.1 `UzPainter.exe look <mesh> --maps <folder> --views <views.json> --out <folder>`: the views table of Assets3D (azimuth, elevation, centre, width; orthographic), lit and base colour pictures, no window
- [x] 1.2 The same from a saved project, without an export before it
- [x] 1.3 Light and tone close to the common render standard of Assets3D: compared with Blender's pictures of one accepted creature, difference reported per view
- [x] 1.4 One sheet with all the views, the concept image beside them when given
- [x] 1.5 Time of a full set of views measured against `paint_look.py`
- [x] 1.6 A close view of each region of the ID map by itself, without a table: the refused eye of the Glutton showed only close up
- [x] 1.7 Idea of the painting session: the look before and after a repaint from the same camera, side by side, with the changed texels marked

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass

## Notes

- 1.1, 1.2: command line only. A session with an open project already has the `capture` tool.
- 1.3: compared on the Glutton's accepted maps with the pictures `paint_look.py` made of them (17 close views of
  1300 x 936, six whole views of 1000 px, `ref_match`), numbers only, over the pixels both pictures cover:
  - the outlines agree in 99.4 to 100 % of their pixels;
  - lit, mean difference of 255: hand_L 2.62, hand 2.79, wrist 3.11, hand_L_back 3.65, guard 3.86, hand_back 3.87,
    back 3.90, side 3.93, whole side 4.02, side_r 4.09, game 4.13, foot 4.15, three_quarter 4.17, front 4.23, hooks 4.40,
    apron 4.42, eyes 4.57, staples 4.69, eyes_q 4.91, buckles 4.94, forearm 5.07, face 5.36, mantle 5.68;
  - it is 1 to 2 darker on average, as light that bounces between surfaces is not traced; correlation 0.95 to 0.996;
  - base colour: 0.85 to 1.04.
- 1.5: 23 views, lit and base colour, with sheets and report: 19.5 s (8 threads, RTX 4090). Blender wrote the 17 close
  views alone in 46 s (times of its files); its whole set, which draws the six whole views twice and starts twice, is
  about a minute and a half (estimate, `paint_look.py` was not run for this).
- 1.6, 1.7: Glutton with `--id` (18 colours) and `--before` its first maps: 31 views, before and after, 54 s. Of the
  changed views found, two are the hands and one the head: the nails were what that repair repainted (89 to 100 % of their
  region changed).
- The images of the preview pass did not move: DX12 and Vulkan regression goldens equal (PREVIEW.md, "Regression goldens").
- 2.3: `tests/preview/test_preview_look.py` (10), `test_preview_viewport.py` and `test_vulkan_viewport_diagnostic.py` (12)
  pass.
