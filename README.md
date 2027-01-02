<p align="center">
  <img src="docs/media/hero.jpg" alt="UzPainter by UZMI GAMES: the Abyssal Glutton, painted in UzPainter" width="100%">
</p>

<p align="center">
  <a href="https://github.com/uzmigames/uzpainter/actions/workflows/build.yml"><img src="https://github.com/uzmigames/uzpainter/actions/workflows/build.yml/badge.svg?branch=main" alt="Build"></a>
  <a href="https://github.com/uzmigames/uzpainter/actions/workflows/tests.yml"><img src="https://github.com/uzmigames/uzpainter/actions/workflows/tests.yml/badge.svg?branch=main" alt="Tests"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-Apache_2.0-e55d2c.svg" alt="Apache License 2.0"></a>
  <img src="https://img.shields.io/badge/Windows-10%2F11_x64-e55d2c.svg" alt="Windows 10/11 x64">
  <img src="https://img.shields.io/badge/DirectX_12-SM_6.6-e55d2c.svg" alt="DirectX 12, Shader Model 6.6">
  <img src="https://img.shields.io/badge/MCP-71_tools-e55d2c.svg" alt="71 MCP tools">
</p>

<p align="center">
  <a href="#install"><b>Install</b></a> ·
  <a href="#from-mesh-to-painted">How it works</a> ·
  <a href="#connect-an-ai-agent">Connect an AI agent</a> ·
  <a href="#reference">Reference</a> ·
  <a href="docs/README.md">Documentation</a>
</p>

UzPainter textures game models with nobody at the brush. An AI agent, or a script, gives it a mesh and a plan. It unwraps, bakes, builds the layers, paints, checks its own work and exports PBR maps, all from the command line, without opening a window.

We wrote it to stop depending on the reference program. Since December 2026 it is the only painter in the [UZMI GAMES](https://github.com/uzmigames) creature pipeline, and it is open source.

<p align="center">
  <img src="docs/media/breakdown.jpg" alt="The Abyssal Glutton: final paint, base color, roughness, normal and wireframe on one figure" width="100%">
</p>

## Painted in UzPainter

Every creature on this page went through it, from demons with molten rock under the skin to a farm hen.

<table>
  <tr>
    <td align="center" width="25%"><img src="docs/media/goatfiend.jpg" alt="Abyssal Goatfiend"><br>Abyssal Goatfiend</td>
    <td align="center" width="25%"><img src="docs/media/gargoyle.jpg" alt="Abyssal Gargoyle"><br>Abyssal Gargoyle</td>
    <td align="center" width="25%"><img src="docs/media/colossus.jpg" alt="Abyssal Colossus"><br>Abyssal Colossus</td>
    <td align="center" width="25%"><img src="docs/media/imp.jpg" alt="Abyssal Imp"><br>Abyssal Imp</td>
  </tr>
  <tr>
    <td align="center" width="25%"><img src="docs/media/broodback.jpg" alt="Abyssal Broodback"><br>Abyssal Broodback</td>
    <td align="center" width="25%"><img src="docs/media/hen.jpg" alt="Farm Hen"><br>Farm Hen</td>
    <td align="center" width="25%"><img src="docs/media/sheep.jpg" alt="Farm Sheep"><br>Farm Sheep</td>
    <td align="center" width="25%"><img src="docs/media/goat.jpg" alt="Farm Goat"><br>Farm Goat</td>
  </tr>
</table>

<p align="center">
  <img src="docs/media/glutton.jpg" alt="The Abyssal Glutton in his larder" width="100%">
</p>

### New on the easel: a moon kirin, a sea serpent and a ram's skull

<p align="center">
  <img src="docs/media/kirin.jpg" alt="The Oxblood Kirin with the Moon saddle in the moon shrine" width="100%">
</p>

<table>
  <tr>
    <td align="center" width="50%"><img src="docs/media/kirin-face.jpg" alt="The face of the Oxblood Kirin"><br>Oxblood Kirin: dark skin with shadow in every fold</td>
    <td align="center" width="50%"><img src="docs/media/voragem-head.jpg" alt="The head of the Voragem, a sea serpent"><br>Voragem: wet scales, horn and amber fins</td>
  </tr>
</table>

<table>
  <tr>
    <td align="center" width="33%"><img src="docs/media/voragem-eye.jpg" alt="The eye of the Voragem from close"><br>Voragem: the eye</td>
    <td align="center" width="33%"><img src="docs/media/voragem-scales.jpg" alt="Scales of the Voragem from close"><br>Voragem: the scales</td>
    <td align="center" width="33%"><img src="docs/media/great-ram.jpg" alt="The Great Ram staff: a ram's skull with green light, horns, feathers and bones"><br>Great Ram, a staff</td>
  </tr>
</table>

### One horse, five coats, a wardrobe of tack

<p align="center">
  <img src="docs/media/horse-portrait.jpg" alt="Portrait of the bay Destrier" width="100%">
</p>

Coat, leather, steel, brocade and heraldry: each coat, saddle and suit of armour is an UzPainter project of its own.

<table>
  <tr>
    <td align="center" width="50%"><img src="docs/media/horse-tournament.jpg" alt="Destrier: Tournament"><br>Tournament</td>
    <td align="center" width="50%"><img src="docs/media/horse-armour.jpg" alt="Destrier: War armour"><br>War armour</td>
  </tr>
</table>

<table>
  <tr>
    <td align="center" width="33%"><img src="docs/media/horse-bay.jpg" alt="Destrier: Bay"><br>Bay</td>
    <td align="center" width="33%"><img src="docs/media/horse-raven.jpg" alt="Destrier: Raven"><br>Raven</td>
    <td align="center" width="33%"><img src="docs/media/horse-white.jpg" alt="Destrier: White, Noble saddle"><br>White, Noble saddle</td>
  </tr>
  <tr>
    <td align="center" width="33%"><img src="docs/media/horse-dapple.jpg" alt="Destrier: Dapple grey"><br>Dapple grey</td>
    <td align="center" width="33%"><img src="docs/media/horse-palomino.jpg" alt="Destrier: Palomino, Traveller saddle"><br>Palomino, Traveller saddle</td>
    <td align="center" width="33%"><img src="docs/media/horse-saddle.jpg" alt="Destrier: The War saddle"><br>The War saddle</td>
  </tr>
</table>

<p align="center">
  <img src="docs/media/herd.jpg" alt="The Farm Ox and its colour variants in front of the barn" width="100%">
</p>

<sub>The models are assets of <i>Tales of Shadowland</i>, © UZMI GAMES, and are not part of this repository or its licence. They were painted in UzPainter; the pictures were rendered with the studio's own scene tools.</sub>

## New in 0.2.0

### Eyes from a few numbers

<p align="center">
  <img src="docs/media/eyes.jpg" alt="Eyes of the Abyssal Glutton, the Goatfiend and the Llama, painted by the eye command" width="100%">
</p>

`UzPainter.exe eye` paints the maps of an eye from a short settings file and a seed: the strands of the iris, a round, slit or level pupil, and a white with blood vessels that grow and fork. No image goes in. One set of 1024 serves both eyes and takes about 4 MB. ([settings](src/eyes/EYES.md))

<sub>Close views on the studio's own heads, drawn with a prototype of the eye shader. These eyes are not in the finished models yet.</sub>

### One material for a whole outfit

<p align="center">
  <img src="docs/media/one-material.jpg" alt="The Destrier with the Moon saddle: four materials before, one after" width="100%">
</p>

`UzPainter.exe merge` paints the maps of several materials into one sheet, with a smaller one for the far levels of detail. Horse, saddle, seat and bridle went from four materials and 256 MB to one material and 64 MB, or 16 MB far away. A variant may dye each piece by the number of a hue: the folds and the wear of the paint stay. The merged mesh and its plan come from the studio's mesh tool; the plan is a documented JSON file. ([numbers and contract](docs/analysis/merge-materials/README.md))

### And also

- **Fine grain without big sheets.** `UzPainter.exe detail` lays small shared tiles of skin, horn, crust, vessels and muscle over a finished set. In UzEngine the Abyssal Gnawer goes from 22.4 MB of textures to 5.8 MB and keeps its grain up close. ([how](src/detail/DETAIL.md))
- **Marks at a point.** A paint plan lays a scar, make-up or stubble where you say, by size and turn, across the cuts of the UV. 24 marks come with the program. ([plan](src/python/PAINT.md))
- **ID maps mended before the paint.** `UzPainter.exe id-map` finds the patches with a wrong label and, when asked, writes a repaired copy. ([how](src/surface/SURFACE.md))
- **Linux x64.** It builds from source there, with Vulkan for the GPU work. Tested on an AMD card only.
- **Cleaner bakes.** `"own_first": true` lets a longer ray win when it shows the part's own region. A triangle without area in the UV no longer stops a bake.
- **Images in a paint plan.** A layer of the type `image` brings pictures in the UV to colour, roughness, metallic, height and emissive.
- **The Python module is now `uzpainter`.** Scripts have to change the name they import; projects are not touched.

Everything is in the [changelog](CHANGELOG.md).

### Coming next, already in the source

<p align="center">
  <img src="docs/media/cloths.jpg" alt="One pair of trousers in five cloths: herringbone, chain mail, quilted diamonds, knitted wool and dragon scales" width="100%">
</p>

One pair of trousers, five cloths, each from a few lines of a paint plan. Stamps fill a whole garment with cloth, chain mail, knitting or scales at their true size in millimetres, as material and as relief, in even lines also where a low mesh is crumpled. The same stamps lay emblems, rivets and buckles at a point, and seams, cords, chains and welds along a line. 199 alphas come with the program. ([how](src/python/PAINT.md#10-stamps), [all of them](docs/alphas/README.md))

<p align="center">
  <img src="docs/media/war-paint.jpg" alt="War paint laid with a brush on the white Destrier: a ring round the eye, bars, a hand, a blue bolt and a spiral" width="100%">
</p>

**A brush for agents:** an agent writes the strokes as points on the model with a pressure, and the paint builds up, runs dry and can be taken away again, over the surface and across the cuts of the UV. Strokes can also fill a whole body by themselves. ([how](src/python/PAINT.md#with-a-brush))

**Height from the bake to UzEngine:** the bake measures how far each scale, board or stone stands out, the paint plan adds the painted relief, and the material gets the depth in centimetres. ([how](src/bake/BAKE.md))

<sub>The trousers and the war paint are trial paints; the finished models look different.</sub>

## From mesh to painted

Six commands take a low-poly mesh to finished maps. The first four each read one JSON file, and every one writes a report the agent can read.

```powershell
UzPainter.exe uv unwrap low.fbx --parts parts.json --out uv        # UVs, seams where nobody looks
UzPainter.exe bake bake.json --out maps                            # mesh maps from the high poly
UzPainter.exe masks uv\low.fbx --recipe masks.json --out masks     # masks that follow the surface
UzPainter.exe paint plan.json --out Creature.uzp --maps textures   # the whole paint, from one plan
UzPainter.exe review Creature.uzp --out review --maps textures     # every material, in numbers
UzPainter.exe look Creature.uzp --out look                         # pictures from every side
```

A paint plan reads like a list of materials:

```json
{"name": "Skin", "id": "skin", "layers": [
  {"type": "swatch", "label": "Flesh", "swatch": "flesh", "tile_cm": 24},
  {"type": "fill", "label": "Blood", "color": [120, 20, 24], "rough": 0.25, "op": 0.8,
   "mask": {"type": "grunge", "name": "grunge_leaks", "tiling": 3, "levels": [0.4, 0.7]}},
  {"type": "relief", "label": "Veins", "map": "H_veins.png", "op": 0.4}
]}
```

And this is what comes out:

<p align="center">
  <img src="docs/media/maps.jpg" alt="Base color, normal and ORM maps of the Abyssal Glutton" width="100%">
</p>

Formats: [UV](src/uv/UV.md), [bake](src/bake/BAKE.md), [masks and transfer](src/surface/SURFACE.md), [paint plan](src/python/PAINT.md), [review](src/review/REVIEW.md), [palettes](src/python/PALETTE.md), [looks](src/preview/PREVIEW.md#looks-uzpainterexe-look).

### Fast enough to try again

| Measured on an RTX 4090 | Time |
|---|---|
| Bake seven maps at 4096 from a high of 2.9 million triangles ([source](src/bake/BAKE.md)) | **12 s** |
| Recolour a finished 62-layer creature from a 3 KB palette ([source](src/python/PALETTE.md)) | **3 s** |

## What is inside

- **Layers that stay editable.** Fills, groups, masks, levels, blend modes, smart masks and grunges, in a `.uzp` project that keeps its revisions. Repaint one region and leave the rest alone.
- **Baking on the graphics card.** Ambient occlusion, curvature, thickness, position, normals and ID, with several ray lengths in one pass.
- **Colour variants without repainting.** One palette file turns a finished creature into another and keeps its masks, relief and roughness.
- **Export for real engines.** PNG, TGA, OpenEXR and DDS, with presets for Unreal Engine, glTF, Blender and UzEngine.
- **Your reference scripts.** A documented subset of the `uzpainter` Python API runs on the embedded CPython 3.13.
- **Clean room.** Built from public sources and black-box observation. No vendor code, no vendor assets.

## Install

**With the installer.** Each version on the [Releases](https://github.com/uzmigames/uzpainter/releases) page has an MSI, which puts `UzPainter.exe` on `PATH`, and a zip that needs no installation.

**From source.** You need Windows 10/11 x64, [Zig 0.15.2](https://ziglang.org/download/0.15.2/release-notes.html) exactly and Python 3.13 on `PATH`. Everything else is in the repository.

```powershell
git clone https://github.com/uzmigames/uzpainter
cd uzpainter
zig build release -Doptimize=ReleaseFast
.\zig-out\release\bin\UzPainter.exe selftest
```

On Linux x64 the same Zig and Python build it into `zig-out/bin`, with Vulkan for the GPU work. There is no Linux package to download yet.

```bash
zig build painter -Doptimize=ReleaseFast
./zig-out/bin/UzPainter selftest
```

On Windows, `zig-out\release` is the whole program: keep the folder together and copy it where you like. GPU commands need DirectX 12 with Shader Model 6.6; `selftest --no-gpu` checks the rest without a card. To build the MSI, see [the release folder](docs/release-folder.md).

## Connect an AI agent

UzPainter is its own MCP server, with 71 typed tools for projects, layers, masks, bakes, exports and captures. For any MCP client:

```json
{
  "mcpServers": {
    "uzpainter": {
      "command": "C:\\Program Files\\UzmiGames\\UzPainter\\bin\\UzPainter.exe",
      "args": [
        "--mcp", "--headless",
        "--roots", "project=D:\\art;mesh=D:\\art;resource=D:\\art;export=D:\\art"
      ]
    }
  }
}
```

- **It survives faults.** A supervisor keeps the connection while the work runs in another process, which it can start again.
- **Long work does not block.** Bakes, exports and captures are jobs with progress and cancellation.
- **It stays in its folders.** Files outside `--roots` are refused, and arbitrary Python is off unless you pass `--allow-python`.
- **It says what it cannot do.** `UzPainter.exe capabilities` lists every operation and its support, and an unsupported call fails instead of guessing.

More in the [MCP contract](docs/architecture/11-mcp-server.md).

## Status

UzPainter is in production at UZMI GAMES and still young: 0.2.0 is its second version.

| Area | Today |
|---|---|
| **Platform** | Windows 10/11 x64 with DirectX 12, where Vulkan is not ready for GPU work. Linux x64 with Vulkan builds from source and was tested on an AMD card only. No macOS build |
| **Quality bar** | The studio's asset review. Equality with the reference program was the first goal and stopped being required in December 2026 ([decision 439](.rulebook/decisions/439-the-goal-is-to-produce-assets-without-reference-at-the-same-quality-and-equality-with-reference-is-no-longer-required.md)) |
| **Same recipe, other tool** | Where a grunge or a smart mask is involved, the result is UzPainter's own pattern, not the reference program's. The export receipt names each such use |
| **Out of scope** | Painting by hand, an editing interface for people, `.spp` and `.sbsar` files |

## Reference

<details>
<summary><b>Commands</b></summary>

`UzPainter.exe --help` prints every option.

| Command | Description |
|---------|-------------|
| `selftest [--out-dir <dir>] [--report <file>] [--no-gpu]` | Hardware, shader, readback and embedded-Python checks with a JSON report |
| `inspect <file.uzp> [--revision N] [--verify \| --recipe]` | Print the project manifest, verify it, or dump its rebuild recipe |
| `export-bundle <file.uzp> <dir\|file.zip> [--revision N]` | Write the project as ZIP + JSON + PNG for humans and tools |
| `store-census --inputs <inputs.json> --assets-root <dir> --work <dir> --out <report.json> [--edits N]` | Project size census |
| `export <file.uzp> --config <config.json> --app-version <version> --build <id>` | Export maps with a reference-style JSON configuration |
| `export --recover <exportPath> [--fixed-names <dir>]...` | Recover an interrupted export publication |
| `run <script.py> [args...] [--gpu-backend dx12\|vulkan] [--gpu-deadline-ms <ms>] [-- args...]` | Run a Python script with the embedded API and facade |
| `capabilities` | Print the capability manifest |
| `assets list [--parity] [--library <dir>]` | List the procedural asset library |
| `uv unwrap <low.fbx\|low.glb> --parts <parts.json> --out <dir>` | Write the UV of a finished low: one island per part, saved only if it meets the limits |
| `uv check <mesh.fbx\|mesh.glb> [--parts <parts.json>]` | Measure the UV of a mesh with the same rules |
| `masks <mesh> --recipe <masks.json> --out <dir> ...` | Masks computed on the surface: parts, distances, rims, veins ([SURFACE.md](src/surface/SURFACE.md)) |
| `transfer <mesh> --from <painted mesh> --maps <dir> --out <dir> ...` | Bring finished maps to another mesh or another UV ([SURFACE.md](src/surface/SURFACE.md)) |
| `merge <plan.json> --out <dir> [--variant <name>]` | Paint the maps of several materials into one sheet, by the plan of a merged mesh ([SURFACE.md](src/surface/SURFACE.md)) |
| `eye <settings.json> --out <dir> [--size 1024]` | Paint the maps of an eye from a few settings ([EYES.md](src/eyes/EYES.md); examples in `assets/eyes`) |
| `detail --plan <plan.json> --out <dir>` | Lay the shared tiles of fine grain in `assets/detail` on a finished set, with the UzEngine material that joins them ([DETAIL.md](src/detail/DETAIL.md)) |
| `alphas [<word>] [--library <dir>] [--sheet <file.png>]` | List the library of alphas that `paint` lays as stamps, and draw them ([the library](docs/alphas/README.md)) |
| `id-map <mesh> --id <id.png> --out <dir> ...` | List and show the small patches of an ID map, and write a repaired copy ([SURFACE.md](src/surface/SURFACE.md)) |
| `bake <plan.json> --out <dir> [--size <texels>] [--gpu-backend dx12\|vulkan]` | Bake the mesh maps of a texture set from one plan: rays of several lengths, regions, a report ([BAKE.md](src/bake/BAKE.md)) |
| `paint <plan.json> --out <file.uzp> [--only <name>,...] [--maps <dir>] [--size <texels>]` | Paint a texture set from one plan, or repaint some of its regions; `marks` lays scars, make-up or stubble of `assets/marks` at a point of the model ([PAINT.md](src/python/PAINT.md)) |
| `maps <file.uzp> --out <dir> [--size <texels>] [--normal opengl\|directx] [--layer <name>,...]` | The maps of a saved project, or of single layers |
| `review <file.uzp> --out <dir> ...` | Each material in numbers, hidden layers and every mask ([REVIEW.md](src/review/REVIEW.md)) |
| `look <file.uzp> --out <dir> ...`, `look <mesh> --maps <dir> --out <dir> ...` | Pictures of a painted model from many cameras ([PREVIEW.md](src/preview/PREVIEW.md)) |
| `recolor <file.uzp> --palette <palette.json> --out <new.uzp>` | The colour variant of a finished paint ([PALETTE.md](src/python/PALETTE.md)) |
| `update <file.uzp> --out <new.uzp> ...` | Bring a finished paint to the current smart masks ([PAINT.md](src/python/PAINT.md)) |
| `cook-uzengine --set <name> --out <dir> ...`, `cook-uzengine --out <dir> --linear <png> ...` | Write a UzEngine texture set from finished maps, or single maps of plain numbers |
| `cache info \| clear` | Inspect or clear the render caches |
| `--preview <file.uzp> [--gpu-backend dx12\|vulkan] [--headless]` | Open the read-only preview window |
| `--mcp [--mcp-http <host>:<port> [--token <token>] [--allow-remote]] [--roots <kind>=<dir>;...] [--gpu-backend dx12\|vulkan] [--allow-python]` | Start the MCP server (stdio by default) |
| `--version` | Version, commit, build mode and production profile, as JSON |

| Option | Description |
|--------|-------------|
| `--headless` (or `UZP_HEADLESS=1`) | Refuse any window; a requested preview is a usage error. Set it for agents |
| `--no-cache` (or `UZP_NO_CACHE=1`) | Disable the render caches for this process and its workers |
| `--threads <n>` (or `UZP_THREADS`) | Before the command: the threads this process and its workers use, so that several run side by side; half of the machine's by default. The results keep their bytes |
| `--memory-gb <n>` (or `UZP_MEMORY_GB`) | Before the command: the memory they plan with. Less of it computes more again, and never changes a result |
| `--gpu-backend dx12\|vulkan` | One backend per process, fixed for its life; no silent fallback (default DX12) |

No command opens a window unless `--preview` asks for one; captures render offscreen. Every other command
runs below normal priority, so the programs in use stay quick while it works.

</details>

<details>
<summary><b>Projects and file formats</b></summary>

A **project** (`.uzp`) is a SQLite database holding revisions, content-addressed blobs and
operation records; every payload is zstd-compressed. The container is an implementation detail:
the **public schema is the JSON manifest**, which `inspect` prints and `export-bundle` writes.
See [project file format](docs/architecture/09-project-file-format.md) and
[project model](docs/architecture/03-project-model.md).

| File | Encoding | Content |
|------|----------|---------|
| `.uzp` | SQLite + zstd | Project: revisions, manifests, blobs, operation records |
| Manifest | JSON | Document: texture sets, stacks, channels, layer trees, sources, resources, mesh maps, bake settings |
| Export configuration | JSON | Reference-style export settings ([`assets/export-presets/`](assets/export-presets/)) |
| Project template | JSON | Channel set and storage format per channel ([`assets/templates/`](assets/templates/)) |
| `capabilities.json` | JSON | Capability manifest generated at build time (`zig build capabilities`) |
| `.uzmat` / `.uztexture` | JSON / binary | UzEngine export preset, written with UzPainter's own code |

</details>

<details>
<summary><b>Python scripting</b></summary>

`UzPainter.exe run <script.py>` hosts a script in the embedded CPython 3.13. Scripts written for
the reference program's documented Python API run against the `uzpainter` facade subset.

| Package | Role |
|---------|------|
| `uzpainter` | The reference program's documented modules; each re-exports documented names only |
| `uzpainter_plugins` | Plugin loading for non-UI `startup/`, `plugins/` and `modules/` folders |
| `uzpainter_facade` | Pure-Python implementation over the native `uzpainter_native` module |
| `uzpainter_native` | Native module (pybind11) over the document, evaluator and exporter |

A documented symbol that is not implemented raises `AttributeError` or `NotYetSupported`; the
capability manifest lists it as a gap. Details: [Python API](docs/architecture/10-python-api.md),
[facade](python/FACADE.md), [native module](src/python/PYAPI.md).

</details>

<details>
<summary><b>Architecture</b></summary>

**Processes.**

One executable, two roles. The process an AI client launches is the one that survives faults:

```
AI client ──stdio / HTTP──→ UzPainter.exe --mcp            Supervisor
                              │  MCP SDK on embedded CPython, command admission,
                              │  mutation lease, durable job ledger
                              │
                              └──named pipe (JSON frames)──→ UzPainter.exe --worker
                                                             One document, project store,
                                                             RHI device, evaluator, bakers,
                                                             exporter, embedded facade
```

`run`, the CLI verbs and `--preview` host the worker role directly in a single process.
Details: [runtime topology](docs/architecture/02-runtime-topology.md).

**Vendored render core.**

```
UzEngine (clean commit) ──copy once──→ thirdparty/uzengine-render-core/
                                         RHI (DX12, Vulkan), shader compiler and cache,
                                         .uztexture header, math, logging
                                            │
                                            └──→ src/render/   UzPainter's GPU layer
                                                 (kernels, TextureReadback, UV raster)
```

There is no link against UzEngine, no submodule, no pin and no patch queue; the copy evolves
independently and its modifications are listed in
[`MODIFICATIONS.md`](thirdparty/uzengine-render-core/MODIFICATIONS.md).

More: [system overview](docs/architecture/01-overview.md), [`docs/architecture/`](docs/architecture/).

</details>

<details>
<summary><b>Repository layout</b></summary>

| Package | Description | Build |
|---------|-------------|-------|
| [`src/`](src/) | UzPainter C++ sources: evaluator, store, export, render, bake, mesh, preview, supervisor, Python host | Zig (`build.zig`) |
| [`python/`](python/) | `uzpainter` facade, `uzpainter_facade` implementation, supervisor (MCP SDK host) | Installed into `bin/python/` |
| [`adapters/`](adapters/) | UzmiGames pipeline adapter (`assets3d`) | Python |
| [`assets/`](assets/) | Project templates, export presets, procedural library, environments, baking defaults | JSON / EXR |
| [`tools/`](tools/) | Repository tooling: capabilities, vendoring, sources, toolchain, installer | Python |
| [`tests/`](tests/) | pytest suites, including the drivers of the native C++ tests | pytest / Zig |
| [`thirdparty/`](thirdparty/) | Vendored UzEngine render core and third-party libraries, each with `ORIGIN.md` | Zig |
| [`docs/`](docs/) | PRD, architecture, roadmap, DAG, task index, analyses | Markdown |

Inside `src/`:

```
src/
├── main.cpp       Command dispatch for UzPainter.exe
├── uzp_core/      Document model, manifest, operation records, transactions
├── store/         Project store (.uzp), inspect, export-bundle, census
├── evaluator/     Layer-stack compositor (fills, masks, levels, blends)
├── render/        GPU layer over the vendored render core (kernels, readback, UV raster, caches)
├── export/        Plan compiler, PNG/OpenEXR writers, padding, presets, receipts
├── mesh/          Mesh importers, certificate, tangents
├── bake/          Baker: rays on the CPU (Embree) or, in production projects, on the GPU (DXR)
├── uv/            UV unwrap and check of a finished low
├── procedural/    Procedural sources and the asset library
├── preview/       Read-only viewport and offscreen captures
├── supervisor/    MCP supervisor, worker IPC, jobs, lease, ledger
├── python/        Embedded CPython host and the native uzpainter_native module
└── selftest/      Hardware, shader, readback and embedded-Python checks
```

</details>

<details>
<summary><b>Conventions</b></summary>

| Category | Convention |
|----------|------------|
| Acceptance | The studio's asset review; a change that should not move the result is held by the SHA-256 values of `tests/*/goldens.json` |
| Revisions | Monotonic integer per committed mutation; results, exports and captures name their revision |
| Resources | Immutable bytes identified by SHA-256 |
| Tangent frame | MikkTSpace |
| Normal maps | OpenGL (+Y) for the Assets3D contract; the UzEngine preset writes DirectX |
| GPU backend | One per process, part of every render receipt |

</details>

<details>
<summary><b>Tests and CI</b></summary>

```powershell
zig build painter                    # development build, into zig-out\bin
python -m pytest tests/<area>        # one subsystem's suite
python -m ruff check <paths>         # lint
python -m mypy                       # strict type-check (files from pyproject.toml)
```

Painting, bake and export are compared with values of our own, in `tests/evaluator/goldens.json`, `tests/bake/goldens.json` and
`tests/export/goldens.json`; the painting ones need a DX12 card. No test needs another painting program.

GitHub-hosted runners have no GPU and no Assets3D checkout, so the workflows run
only what is valid without them (`UZP_NO_GPU=1`). Python tool versions are pinned in `.github/ci-constraints.txt`.

| Workflow | Runner | Runs |
|----------|--------|------|
| `codespell.yml` | Ubuntu | Codespell on the tree |
| `lint.yml` | Ubuntu | `ruff check`, `ruff format --check` |
| `typecheck.yml` | Windows | `mypy` (files from `pyproject.toml`) |
| `build.yml` | Windows | `zig build painter`, every native test executable, `UzPainter.exe selftest --no-gpu` |
| `tests.yml` | Windows | The CPU-only pytest subset seen passing in a CI-like run; excluded paths and reasons are listed in the file |
| `audit.yml` | Ubuntu, Windows | `pip-audit` (CI packages, shipped wheels), the repository guard, vendoring and source checks; weekly as well |
| `release.yml` | Windows | On a `v*` tag, or by hand: the release folder, its MSI (installed, run and removed on the runner), the zip and their SHA-256; for a tag, a **draft** release with them ([release folder](docs/release-folder.md)) |

</details>

<details>
<summary><b>Third-party dependencies</b></summary>

All dependencies are vendored under [`thirdparty/`](thirdparty/), each with an `ORIGIN.md` and a
`MANIFEST.json`: the UzEngine render core, CPython 3.13 (embeddable) and its wheels, pybind11,
Agility SDK, DirectX-Headers, DirectXMath, DXC, D3D12MA, Vulkan-Headers, volk, VMA, SPIRV-Reflect,
Embree, MikkTSpace, ufbx, fastgltf, simdjson, SQLite, zstd, zlib, spng, tinyexr, etcpak, spdlog,
Tracy and the Visual C++ runtime. Attribution is in [`NOTICE`](NOTICE).

</details>

## Documentation

| Where | What |
|-------|------|
| [Documentation index](docs/README.md) | Reading order and map of the docs |
| [Lessons](docs/lessons.md) | Read before starting work: the mistakes already made, by kind of work |
| [Architecture](docs/architecture/01-overview.md) | System context, vocabulary, components ([all documents](docs/architecture/)) |
| [PRD](docs/prd.md) / [Vision](docs/vision.md) | Product requirements and goals |
| [Roadmap](docs/roadmap.md) / [DAG](docs/dag.md) / [Task index](docs/task-index.md) | Phases and gates, dependency graph, rulebook tasks |
| [Clean room](docs/licensing-and-clean-room.md) / [Approved sources](docs/approved-sources.md) | Licensing policy and permitted sources |
| [Analyses](docs/analysis/) | Historical evidence; not implementation inputs until cleared |
| [Changelog](CHANGELOG.md) | Changes, task by task |

## Contributing

Before contributing, follow the [implementation reading guide](docs/README.md#reading-order),
[clean-room rules](docs/licensing-and-clean-room.md) and [approved-source index](docs/approved-sources.md).
Install the repository's commit guard once per clone:

```powershell
git config core.hooksPath .githooks
```

Run the checks required by the affected subsystem. Commits follow Conventional Commits (`feat`,
`fix`, `docs`, `refactor`, `perf`, `test`, `build`, `ci`, `chore`).

## License

[Apache License 2.0](LICENSE) — Copyright 2026 UzmiGames. See [NOTICE](NOTICE) and the
[licensing and clean-room policy](docs/licensing-and-clean-room.md).
Behaviour is implemented from permitted public sources and black-box observations; vendor code,
assets and recorded outputs are not redistributed.

<p align="center">
  <br>
  <img src="docs/media/uzmi.png" alt="UZMI GAMES" width="72"><br>
  <sub>Made by <a href="https://github.com/uzmigames">UZMI GAMES</a></sub>
</p>
