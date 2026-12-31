# Lessons: read before you start

Written 2026-12-31. Read the top five, then the part about the work you are about to do.
"Decision N" is `.rulebook/decisions/N-*.md`; a hex number is a commit; "session notes" are what the coordinator saw or measured from 27 to 31 December; this page is where they are kept.
Learned something that costs time twice? Add it here, one to three lines with its source, and take out what stopped being true.

**The five that cost most time**

1. Ship usable pieces. About 10 padding rounds with no budget and 203 decisions in 4 days delivered no piece ([review, 10-18](analysis/proposal-delivery-review/)).
2. The goal is production at the accepted quality, not equality with the reference program. Chasing equality kept most tasks open ([439](../.rulebook/decisions/439-the-goal-is-to-produce-assets-without-reference-at-the-same-quality-and-equality-with-reference-is-no-longer-required.md)).
3. The owner judges pictures, not metrics. Work that passed every check was still rejected for missing depth ([pipeline lessons](analysis/assets3d-pipeline/07-lessons-and-pitfalls.md)).
4. Test only what you changed, and one GPU run at a time. Agents spent 60 to 80 % of their time waiting on tests ([CLAUDE.md](../CLAUDE.md), "Test time budget").
5. One build at a time, and nobody edits native sources while it runs. A mixed cache gave a hang that looked like our bug (decision 041).

## Working with the owner

- Ask only in the question box. A question written in the text is not seen (session notes).
- Show a result as soon as it exists, and create a task for each work when it starts (session notes).
- "Continue" means keep going: a finished test run, commit or slice is not the end of the task ([learning](../.rulebook/learnings/2026-10-23T03-08-56-continue-implementation-means-complete-open-rulebook-tasks-sequentially.md)).
- Report progress as pieces delivered, not tasks or decisions counted ([learning](../.rulebook/learnings/2026-10-18T15-05-22-uzpainter-proposal-intact-but-undelivered-at-main-c07e787-no-gate-past-g0-effort-off-the-critical-path.md)).
- Put a written time budget on any hunt for an exact result before it starts (same).
- An approval the owner did not understand is not an approval. Explain the effect, and never sign an exception for them (same).
- The other company's program is "the reference program". Its name stays only in [licensing](licensing-and-clean-room.md) (38bdb6c5).
- The clean-room rules still hold: read them before opening any outside source ([licensing](licensing-and-clean-room.md), decision 002).
- A denied tool call is not done another way. Ask, naming the files and the effects (session notes).

## Agents and sessions

- At most 4 agents at once (owner, session notes).
- Agents run out of context at 150 to 170 k tokens. Give small tasks and a handoff file, and start a new agent from the file (session notes).
- Give an agent work that does not wait. One that waited for permission to edit ran out of context (session notes).
- An agent that cannot compile yet can leave its edits as one script with asserted anchors. It applied and compiled at the first try (session notes).
- Run independent groups side by side. One long serial queue made the owner ask why nothing moved (session notes).
- Parallel agents share one checkout and own separate files. No worktrees, no temporary folders, no copies of the repository ([AGENTS.override.md](../AGENTS.override.md)). This wins over older text in `CLAUDE.md` that allows worktrees.
- Review a friend's pull request twice and independently, prove real models byte-equal on Windows, then join it with the author's commits (session notes, 35c50896).
- A text model that did not see the code invents file names. Check its proposals against the code ([learning](../.rulebook/learnings/2026-10-24T20-53-58-coordinate-the-existing-vs-code-claude-session-by-peer-name-and-shared-reply.md)).

Rulebook tool faults seen on this machine:

- A decision status update changes only the `.metadata.json`; copy it into the `.md` ([learning](../.rulebook/learnings/2026-10-10T04-32-58-rulebook-memory-decision-update-does-not-re-render-the-markdown-status.md)).
- `rulebook_task create` refuses `phase<N>.<M>_` ids. Create with `phase<N>_`, then rename the folder ([learning](../.rulebook/learnings/2026-10-10T17-49-17-rulebook-task-create-rejects-sub-phase-ids-phasen-m-create-with-phasen-then-rename-the-folder.md)).
- Check acceptance conditions for loops, not only the task dependencies. A plan with no loop in its edges had one in its checklists ([learning](../.rulebook/learnings/2026-10-13T05-11-39-acceptance-dependency-checks-must-include-deferred-qualification-conditions.md)).

## Building and native code

- One `zig build` at a time; no native edit while it runs ([AGENTS.override.md](../AGENTS.override.md)). Editing even a comment during a fresh-build test fails it with "a build input changed" (session notes).
- A hang, crash or odd value right after a struct layout change, in only some programs: suspect the cache before the code. Purge `.zig-cache` when nobody builds; do not patch around it (decision 041).
- Headers, `#include`d tables, `#embed` files and resource scripts are now part of each file's cache key, after a stale program ran in a test (decisions 147, 394, 442). A new kind of build input must be added to the key, or it is refused.
- A native test program must never open a Windows error or debugger dialog on the owner's desktop (7f6fbbe5, `tests/no_error_dialogs.h`).
- A heavy command must leave the machine usable: below normal priority and half of the threads unless `--threads` says otherwise (06cf4b1b).
- A release build for any timing or painting; Debug is far too slow ([release folder](release-folder.md)).
- Before you blame our code for a slow machine, look at what holds the card. A local 3D generator held 21.5 of 24 GB (session notes).

## Tests

- Run the tests your change touches, once. GPU tests only for GPU or native changes. Long runs go in the background, with no polling ([CLAUDE.md](../CLAUDE.md)).
- The full suite is the coordinator's job, once per merge batch. `CLAUDE.md` says to run it in a worktree; the newer no-worktree rule wins, so run it in this checkout.
- Painting, bake and export are held by our own SHA-256 values (`tests/*/goldens.json`). The comparison with the reference program is gone, with `parity/` and its tools (e7e7767a).
- Before deleting comparison files, record our own expected values from the working program, then delete, then run (session notes).
- A test must not read a working folder: it skips silently once the folder is cleaned. Compare the number of skipped tests before and after ([recording lessons](analysis/reference-recordings-lessons/01-lessons.md), B4).
- Do not pass `--basetemp`. pytest keeps only the latest run ([AGENTS.override.md](../AGENTS.override.md)).
- The painting goldens use a program of their own (private prefix), so other build steps can run meanwhile (session notes).
- CI has no GPU: it proves only the CPU part ([README](../README.md)).

## Numbers, colour and normals

- Change the look only with a way to prove the rest did not move: same bytes from real assets, or a difference you can explain ([AGENTS.override.md](../AGENTS.override.md)).
- Give every colour input an explicit range and colour space. 0-255 colours sent unscaled became white ([pipeline lessons](analysis/assets3d-pipeline/07-lessons-and-pitfalls.md), aab929b in Assets3D).
- Average colour as light (linear); renormalise averaged normals; treat ORM as data ([surface](../src/surface/SURFACE.md), [experiment](analysis/uz-material-format/05-experiment-result.md)).
- An sRGB texture on a Normal input is refused before mips are made (4e5c12fa).
- A Height image tagged `Raw` read as signed gave slopes twice too strong. It is read as 0 to 1 now ([production rules](../src/evaluator/PRODUCTION.md)).
- Height is stored in 16 bits after every layer, even under a black mask, so one layer more can move a Normal by 1 code (phase6_repaint-stays-local, 1.2).
- Tangents are MikkTSpace. The bake request's default bitangent is per vertex (decision 031), but a bake plan sets per fragment (`src/bake/bake_plan.cpp`). Match the consumer.
- Every normal map needs its green direction named: OpenGL for Assets3D, DirectX in the UzEngine set ([export](../src/export/EXPORT.md)).
- A painted relief can point inwards in a crease. The UzEngine cook refuses negative Z unless `--negative-z mirror` or `rgb` is chosen (same).
- A mesh needs finite, non-degenerate tangents: zero corner normals gave 2,641 black texels in a re-export from the reference program ([pipeline lessons](analysis/assets3d-pipeline/07-lessons-and-pitfalls.md)).
- Specular weight is part of a material: with the default, felt got a grey veil of +20 to 30 in G and B (same).
- Comparing 16-bit maps: Pillow hides RGB16 differences (same).

## UV

- Check every island, single triangles included, and count flipped triangles by signed area: an automatic unwrap mirrored about half the charts ([pipeline lessons](analysis/assets3d-pipeline/07-lessons-and-pitfalls.md)).
- Do not paint on a low that lost layers or parts. Check the geometry before the UV, and the low with its normal after the bake (same).
- Judge sharpness in measured texels per cm, not in map size. One 4K sheet gave a skull 19 px/cm; three sets gave it 80 (same).
- A fibre tile with one angle per UV island fits only the middle of an unrolled cone (session notes; the cause is a guess).
- Unwrap speed work is safe to check by file hash: placement went from 1734 to 50 s on 34 meshes with the same files (eb42e4e4).

## Bake

- Make all maps in one run from one plan. The time went into starting the program again for each ray length and map: a head takes 17 s, a 4096 body 6 min 42 s (5efe07eb).
- A short ray that starts under a bent plate meets the core below it; `own_first` in the plan lets a longer ray correct it (5efe07eb).
- A triangle with no area in the UV is no longer refused; it covers no texel (93d30c01).
- A halo from a rounded low is a geometry fault: fix the geometry, a cage does not help ([pipeline lessons](analysis/assets3d-pipeline/07-lessons-and-pitfalls.md)).
- Bind every map to its mesh, UV and triangulation; old maps on a new mesh were used by mistake. Never re-triangulate after the bake (same).
- Keep misses visible and never silently repair used surface (same).
- AO and curvature on the card differ from the processor's by at most 0.004 of an 8-bit step, and took 36 s of processor instead of 215 (597b8549).

## Painting and masks

- Build masks from the 3D shape (high relief, AO, part and vein masks), not by hand (decision 440, [pipeline lessons](analysis/assets3d-pipeline/07-lessons-and-pitfalls.md)).
- Give sizes in centimetres. A procedural scale with no unit was nearly subpixel at one value and broad spots at another (pipeline lessons).
- Plain noise reads as something else: uniform cells look like reptile, over 10 % fine stains look like camouflage (same).
- Veins: random walks look like worms, a rooted tree shows a star at each repeat; a tree on a wrapping random net works (session notes).
- An iris needs layered, stretched noise. Strokes drawn one by one look drawn (session notes).
- Procedural dirt alone was rejected; colour sampled from reference images and placed by 3D masks was accepted (pipeline lessons).
- Changing colour by trial hides the cause. Look at base colour, normal, roughness and lighting one at a time (same; the card calls this a hypothesis).
- Texels between islands hold the nearest island's colour, whatever the ID map says. Measure a region on its islands (a2f8c541).
- A flat fill had to cover the whole swatch, which left 5 to 12 % visible; use `tone`, `rough` and `detail` on a swatch layer (742358f2).

## Look and pictures

- Before using a picture as ours, prove the model was painted in UzPainter: a `.uzp` in `Final/` or its docs ([learning](../.rulebook/learnings/2026-12-28T00-35-02-showcase-pictures-prove-which-program-painted-the-model-before-using-it.md)).
- Frame the whole figure, centred, with room around. Start from the creature's own `Screenshots/` (same).
- `look` camera: [azimuth, elevation, [x, y, z] in metres with Z up and the front at -Y, width in metres] (session notes).
- Decide a format by unnamed A/B/C pictures, order mixed per picture, sizes told after the choice (session notes).
- Result of that: a 2 mm texel on the base plus a shared fine detail tile. 3.9 mm lost at 2 m. Seen on one creature of each size ([second round](analysis/uz-material-format/06-second-round.md)).
- The preview must use the map's normal as it is. A rule that flattened steep slopes made a crust look like melted plastic (decision 441).
- Compare under the same light, framing and camera. Exposure is not colour ([pipeline lessons](analysis/assets3d-pipeline/07-lessons-and-pitfalls.md)).
- Look close at each region (`look --id`): a refused eye showed only close up (phase6_look-without-blender).
- Eyes: the iris inside a body sheet had 38 to 91 texels; a set of its own gives 676. The owner still asks for veins and detail ([eyes](analysis/eyes/README.md)).

## Export, formats and engine

- Merging materials: find each texel by the old UV of its own triangle, never by the nearest surface ([merge](analysis/merge-materials/README.md)).
- Decide the bit depth of a map before painting in batches (session notes).
- 8192 sheets only for a display model or a very large creature; 4096 is the normal maximum (owner, [merge](analysis/merge-materials/README.md)).
- The export must not change the mesh it was given, and must say which project and round it came from ([pipeline lessons](analysis/assets3d-pipeline/07-lessons-and-pitfalls.md)).
- Unreal 5.6 imports no block-compressed DDS: give it PNG or TGA (decision 439).
- A UzEngine set can be checked against its source maps. The engine itself had not been run on it (32ee638b).
- Speed up without changing bytes and prove it: one export went from 242 s and 32 GB to 73 to 85 s and 9 GB (phase6_faster-export).
- A file held by another program makes a rename fail; try again (7b05e743).

## Release and licences

- `dxil.dll` is not ours to ship (6a05b0d3).
- Microsoft terms (Agility SDK, Visual C++ runtime) need the owner's yes, and users must see them (same).
- Native wheels need the notices of what they link (6a05b0d3, 35c50896).
- The MSI must put the program on PATH; only installing and removing it in CI showed it did not (b1f85f91).
- A version lives in three files, held equal by a test; no release blocker may be open ([release folder](release-folder.md)).
- A licence can exclude countries: check before adopting a model or library ([learning](../.rulebook/learnings/2026-10-13T09-15-21-local-image-to-3d-on-the-rtx-4090-feasible-at-1024-3-parity-with-meshy-7-1-unproven-fusion-not-fixed.md)).

## Windows and disk

- Pass absolute paths and name the target project in every call. A `/e/...` path resolved on the current drive and made stray folders ([pipeline lessons](analysis/assets3d-pipeline/07-lessons-and-pitfalls.md)).
- Read program arguments as UTF-8 from the wide command line (1bacca99), and allow long shader cache paths (2b71834e).
- Exit code 0 and a filtered log have both hidden failures. Read the full output and check the files ([pipeline lessons](analysis/assets3d-pipeline/07-lessons-and-pitfalls.md)).
- `.zig-cache` reached 103 GB; after a clean build it is 0.9 GB. Delete it past about 20 GB, never during a build ([recording lessons](analysis/reference-recordings-lessons/01-lessons.md), B5).
- Throwaway files go flat in `tmp/scratch/`; a script used twice or cited goes to `tools/` or `scripts/` and is committed ([AGENTS.override.md](../AGENTS.override.md)).
- Do not create folders under another account or a sandbox inside the project: they cannot be deleted later (recording lessons, B8).
- Before replacing a copy of the program others use: warn every session, prove their results are the same, and keep the old one as `UzPainter-<sha8>.exe` ([AGENTS.override.md](../AGENTS.override.md)). One copy per project.

## Deleting and renaming

- Before a clean-up, write what the leftovers taught and commit it ([AGENTS.override.md](../AGENTS.override.md)).
- List by size, search the project for the names, keep by hash what exists nowhere else, then delete, build and run ([recording lessons](analysis/reference-recordings-lessons/01-lessons.md)).
- After removing files, search for their paths and for headings used as anchors: tests and provenance records fail later (session notes).
- Bulk rename with a script that has a table and a dry list, and read the list. Rename the native module before the script module, or both get mixed; a blind rewording also hit our own class (session notes).
- Delete a branch when its squash is committed; `git branch --merged` does not list squashed ones (recording lessons, B9).

## Measuring against any outside program

- Write the checker first and try it on a made-up answer; list what acceptance reads before recording ([recording lessons](analysis/reference-recordings-lessons/01-lessons.md), A3, A4).
- Compare that program with itself before calling a difference our bug: the reference program changed between two runs of the same steps (A5).
- One recording of events is not evidence; repeat it in a fresh process (A6).
