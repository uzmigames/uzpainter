#pragma once

// The eye maps of `UzPainter.exe` (`EYES.md`). No GPU, no window:
//
//   eye <settings.json> --out <dir> [--size <texels>]
//
// The report goes to `out`; a refusal is one line of JSON on `err`, {"error": "<reason>"}. Exit status: 0 done,
// 1 failed, 2 usage error.

#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace uzp::eyes {

bool IsEyeCommand(std::string_view verb);
int RunEyeCommand(const std::vector<std::string>& args, std::FILE* out, std::FILE* err);

}  // namespace uzp::eyes
