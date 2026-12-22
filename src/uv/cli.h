#pragma once

// The UV verbs of `UzPainter.exe` (`UV.md`). They use no GPU and open no window:
//
//   uv unwrap <low.fbx|low.glb> --parts <parts.json> --out <dir>
//       makes the UV and writes <low>.fbx, <low>.glb, uv-report.json and uv-layout.png in <dir>;
//       when the result misses a limit, prints the report and writes nothing
//   uv check <mesh.fbx|mesh.glb> [--parts <parts.json>]
//       measures the first UV set of a file and writes nothing
//
// The report goes to `out`, progress and errors to `err`. Exit status: 0 every check passed, 1 a
// check or the command failed, 2 usage error.

#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace uzp::uv {

bool IsUvCommand(std::string_view verb);
int RunUvCommand(const std::vector<std::string>& args, std::FILE* out, std::FILE* err);

}  // namespace uzp::uv
