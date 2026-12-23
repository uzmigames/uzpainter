#pragma once

// Files and arguments of the command-line tools of one input file (`uv`, `masks`, `review`): paths in UTF-8,
// whole files, outputs moved into place.

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace uzp::uv {

/// Arguments the usage text answers; exit status 2.
struct UsageError {
    std::string message;
};

// Arguments are UTF-8 (src/main.cpp); a narrow `fs::path` would read them in the ANSI code page.
std::filesystem::path FromUtf8(std::string_view text);
std::string Utf8(const std::filesystem::path& path);

/// Throws `UvError`.
std::string ReadFile(const std::filesystem::path& path);

/// Writes beside `path` and moves the whole file into place. Throws `UvError`.
void WriteFile(const std::filesystem::path& path, const std::string& bytes);

/// One input file and `--name value` options, from `args[first]` on. Throws `UsageError`.
struct Arguments {
    std::filesystem::path input;
    std::map<std::string, std::string> options;
};
Arguments ParseArguments(const std::vector<std::string>& args, std::size_t first, const std::vector<std::string>& known);

}  // namespace uzp::uv
