> Start with [docs/lessons.md](../../lessons.md): what still holds, from the whole project.

# Lessons of the reference recordings and of the leftovers they produced

Written 2026-12-24, before the working folders `oracle-work` and `oracle-inbox` (52 GB) and the merged branches were
deleted. Three small things stay in them: the 34 recordings the store lacks, the records of the Sash v5 and Tunic v10
current rounds without their arrays, and the text of the material survey. It says what went wrong, how it showed, and what to do next time. What the reference program does is documented elsewhere
(`parity/`, `.rulebook/decisions/`); this file is about the mistakes on the way. Dates are 2026.

Read part A before anything is recorded from the reference program again or after a reference update, part B before a long test or build
campaign, a clean-up, or an update of a program copy.

## Part A. Recording from the reference program

| # | What went wrong | What to do |
|---|---|---|
| A1 | **An image name that ends in 1001 or more is read as a tile number.** Ten padding probes on `uv-ramp-1024.exr` and `uv-ramp-2048.exr` exported one flat colour and were void; `uv-ramp-512.exr` worked (decisions 160, 166, 167). | Name inputs `...-n1024`. A test refuses the bad names. Before admitting a run, look that its maps are not uniform and that the resource kept its name. |
| A2 | **One refused step threw the whole recording away.** The reference program refuses the sRGB space on channels that are not sRGB8, and step 33 ended the run (decision 160). | A step that may be refused is recorded as an attempt, so the refusal is the answer (decision 156). |
| A3 | **The checker ran only after the recording, three times.** On 10-26 the raw read-out was recorded and refused ("step outcome"), recorded again and refused ("authored readback differs"), and passed at the third version. | Write the checker first and run it on a made-up record of the expected answer. Validate a run before admitting it: the store is write-once, so a bad record stays and the next one needs a new name. |
| A4 | **A recording of 639 values lacked the three that acceptance needed** (tangent space, workflow, mesh unit scale; 10-26). A second session was needed for them. | List what acceptance reads, and check that list against the request before the reference program opens. |
| A5 | **The reference program differs from itself.** In the last study 159 of 372 recordings, and 1788 of 11729 maps, changed between two recordings of the same steps. | Compare the reference program with the reference program before calling a difference our bug. Record twice in one session and once after save and reopen; keep the first as the target (decisions 032, 034). |
| A6 | **One recording held a race, and a gate stayed red for it.** Two late events of a mesh reload landed two steps later in one run; eight later recordings agreed with each other and not with it (decision 404). | A single recording of events is not evidence. Repeat it, once in a fresh process, before writing code to match it. |
| A7 | **The reference program crashed twice.** Once while writing the legacy preset export (step 40), once on the probe that followed the texture throttling probe (decisions 101, 205). | Restart the reference program after the throttling probe. After a crash, retry once in a new process, then split the step out under its own name. |
| A8 | **A refresh of 301 recordings was lost when the reference program stopped answering** (10-23, `WinError 10061`): 1.5 GB in quarantine, and the refresh started again. | Do not start a full refresh while the machine is in other use. The refresh resumes a refused golden, but not a session whose identity it cannot read. |
| A9 | **The machine changed, not the reference program.** A driver and Windows update on 11-08 made every OCIO session "another environment". | After such an update run `python -m tools.parity.envelope check`; for OCIO, record the admitted control again and compare it (decision 405). |
| A10 | **The interface was driven blind.** Four configuration surveys in a row were refused (10-25/26): another reference program was open, the lock was refused, and twice another window covered the button. Other runs did not find the panels or the menu. | Before the first click: no other reference program, lock held, the reference program's window in front and uncovered. The refusals were right: they stopped a click on somebody else's window. |
| A11 | **A session began with too little memory** ("insufficient commit headroom", 10-26) after its first half had been recorded. | Check free memory for the whole sequence at the start. |
| A12 | **Small rules of the reference program's Python API that cost runs.** A colour property of a material wants `Color`, not a tuple. The UV size cannot be set in the physical-size scale mode. Several source calls are "only valid in multi channel context". Legacy colour calls refuse in a colour-managed project. | Test each new call once in a survey, before it goes into a long request. |

## Part B. Work that leaves nothing behind

| # | What went wrong | What to do |
|---|---|---|
| B1 | **Working files were never deleted after admission.** The store that the tests use has 8.5 GB; the leftovers next to it had 52 GB. | A run ends with its clean-up: once `store verify` passes, delete its inbox run and its working folder. |
| B2 | **The same thing was kept twice.** The 12.1.5 refresh is there under two spellings of its folder (`+` and `_`, 1.7 GB each), and the stability study of 10-11 has an unfinished run next to the good one. | When a folder name or a tool changes, move or delete the old folder in the same change. An interrupted run is deleted when the next one passes. |
| B3 | **Admitted and not admitted looked alike.** Of 1105 inbox runs, 1071 are wholly in the store; 34 hold 22 MB that exist nowhere else, and nothing marked them. | Before deleting recordings, compare hashes with the store and keep what it lacks. Say in the task which runs were left out, and why. |
| B4 | **A test read a working folder.** `test_sash_current.py` checks the real records of five Sash runs there and is skipped when they are gone, so a careless clean-up would have removed the check without a red test. | What a test needs goes into the store. Before deleting a folder, search the tests for its name, and compare the number of skipped tests before and after. |
| B5 | **The Zig cache grows without limit.** It had 103 GB; after a build from zero it has 0.9 GB and the build takes 3.5 minutes. | Delete `.zig-cache` between two pieces of work when it passes about 20 GB, never during a build. |
| B6 | **Tests and diagnostics left whole builds.** `scripts/tmp` had 26 GB (24 MB were worth keeping), pytest's folders 7 GB, test programs in `zig-out` 2 GB. | A diagnostic writes flat into `tmp/scratch/` and is deleted with the commit. A test does not copy the `bin` folder when it can read the installed one. |
| B7 | **Helpers were cited but not committed**, so nobody could tell rubbish from evidence. About 170 small scripts had to be kept for that reason. | A script used twice or cited goes to `tools/` or `scripts/` with its first use. |
| B8 | **Folders nobody can delete.** About 40 old test folders refuse access without administrator rights. | Do not create folders under another account or a sandbox inside the project. |
| B9 | **199 branches, 166 of them already in `main`.** With squash merges `git branch --merged` does not list them. | Delete a branch when its squash is committed. To check old ones: `git cherry main <branch>` without a `+` line. |
| B10 | **Two copies of the program in one project.** The second was made for speed and only added doubt about which one to use. | One copy, the best build, replaced by the rule in `AGENTS.override.md`. |

## Order of a clean-up

1. List what is there, by size, and what the project names (`git grep`).
2. Compare recordings with the store by hash; keep what exists nowhere else.
3. Write here what the leftovers taught, and commit it.
4. Delete, then build and run the program's own test once.
