#pragma once

// The verbs of `UzPainter.exe` that make or open a project's work without Python or a window; only `bake`
// uses the GPU, when there is one:
//
//   bake <plan.json> --out <dir> [--size <texels>] [--gpu-backend dx12|vulkan]
//       writes the mesh maps of a bake plan and a report (src/bake/BAKE.md); it needs no project
//   paint <plan.json> --out <file.uzp> [--only <name>[,<name>...]] [--maps <dir>] [--size <texels>]
//         [--normal opengl|directx]
//       makes the project of a paint plan, or repaints the one it made, and exports its maps
//       (src/python/PAINT.md)
//   maps <file.uzp> --out <dir> [--size <texels>] [--normal opengl|directx] [--texture-set <name>]
//        [--layer <name>[,<name>...]]
//       exports the maps of a project, or the ones of root layers alone with their coverage as alpha
//       (src/python/PAINT.md §8); the project is only read
//   review <file.uzp> --out <dir> [--maps <dir>] [--id-map <id.png>] [--names <names.json>]
//          [--texture-set <name>] [--layers on|off]
//       writes paint-review.json and paint-review.png in <dir> (src/review/REVIEW.md); the project
//       is only read
//   recolor <file.uzp> --palette <palette.json> --out <new.uzp>
//       writes a copy of the project with the colours of the palette (src/python/PALETTE.md); the
//       project is only read, and <new.uzp> must not exist
//   update <file.uzp> --out <new.uzp> [--maps <dir>] [--size <texels>] [--against <dir>]
//          [--names <names.json>] [--normal opengl|directx]
//       writes a copy of the project with the current version of UzPainter's own masks
//       (src/python/PAINT.md §5); the project is only read, and <new.uzp> must not exist
//
// The report goes to `out`, errors to `err`. Exit status: 0 done, 1 failed, 2 usage error.

#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace uzp::python {

bool IsProjectCommand(std::string_view verb);
int RunProjectCommand(const std::vector<std::string>& args, std::FILE* out, std::FILE* err);

}  // namespace uzp::python
