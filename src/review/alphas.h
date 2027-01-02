#pragma once

// The library of alphas of `UzPainter.exe` (`python/PAINT.md`, "The library of alphas"), listed and drawn. No GPU, no window:
//
//   alphas [<word>] [--library <dir>] [--sheet <file.png>]
//
// The list goes to `out`; a refusal is one line of JSON on `err`, {"error": "<reason>"}. Exit status: 0 done,
// 1 failed, 2 usage error.

#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace uzp::review {

bool IsAlphasCommand(std::string_view verb);

/// `args` holds the command line without the program name, the verb first.
int RunAlphasCommand(const std::vector<std::string>& args, std::FILE* out, std::FILE* err);

}  // namespace uzp::review
