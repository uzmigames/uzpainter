#pragma once

// The shared fine detail of `UzPainter.exe` (`DETAIL.md`). No GPU, no window:
//
//   detail --plan <plan.json> --out <dir>
//
// The report goes to `out`; a refusal is one line of JSON on `err`, {"error": "<reason>"}. Exit status: 0 done,
// 1 failed, 2 usage error.

#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace uzp::detail {

bool IsDetailCommand(std::string_view verb);

/// `args` holds the command line without the program name, the verb first.
int RunDetailCommand(const std::vector<std::string>& args, std::FILE* out, std::FILE* err);

}  // namespace uzp::detail
