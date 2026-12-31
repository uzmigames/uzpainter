#pragma once

// The surface verbs of `UzPainter.exe` (`SURFACE.md`). They use no GPU and open no window:
//
//   masks <mesh> --recipe <masks.json> --out <dir> [--parts <parts.json>] [--id <id.png>]
//         [--material <name>] [--size <texels>] [--padding <texels>] [--unit-cm <centimetres>]
//       computes the part masks of a mesh and writes <mask>.png each and masks-report.json in <dir>
//   transfer <mesh> --from <painted mesh> --maps <dir> --out <dir> [--normal-format opengl|directx]
//         [--within <centimetres>] [--size <texels>] [--padding <texels>] [--material <name>]
//         [--from-material <name>] [--unit-cm <centimetres>] [--from-unit-cm <centimetres>]
//       writes the PNG files of <maps> for the UVs of <mesh>, and transfer-report.json, in <out>
//   merge <plan.json> --out <dir> [--variant <name>]
//       paints the maps of several materials into one sheet by the plan of a merged mesh, and
//       merge-report.json, in <out>; a refusal is one line of JSON, {"error": "<reason>"}
//   id-map <mesh> --id <id.png> --out <dir> [--legend <legend.json>] [--smallest <square centimetres>]
//         [--fill <colour,colour,...>] [--smooth <centimetres>]
//         [--boxes <boxes.json> --high <mesh> --labels <labels.npy>]
//         [--material <name>] [--unit-cm <centimetres>] [--high-unit-cm <centimetres>]
//       lists and shows the small patches of an ID map, and writes a repaired copy when asked
//
// The report goes to `out`, errors to `err`. Exit status: 0 done, 1 failed, 2 usage error.

#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace uzp::surface {

bool IsSurfaceCommand(std::string_view verb);
int RunSurfaceCommand(const std::vector<std::string>& args, std::FILE* out, std::FILE* err);

}  // namespace uzp::surface
