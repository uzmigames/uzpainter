#include "uv/files.h"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <system_error>
#include <utility>

#include "uv/piece.h"

namespace uzp::uv {

namespace fs = std::filesystem;

fs::path FromUtf8(std::string_view text) { return fs::path(std::u8string(text.begin(), text.end())); }

std::string Utf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::string ReadFile(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream bytes;
    if (file) bytes << file.rdbuf();
    if (!file) throw UvError("cannot read " + Utf8(path));
    return std::move(bytes).str();
}

void WriteFile(const fs::path& path, const std::string& bytes) {
    const fs::path partial = fs::path(path) += ".partial";
    {
        std::ofstream file(partial, std::ios::binary | std::ios::trunc);
        file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!file.flush()) throw UvError("cannot write " + Utf8(partial));
    }
    std::error_code error;
    fs::rename(partial, path, error);
    if (error) {
        std::error_code ignored;
        fs::remove(partial, ignored);
        throw UvError("cannot write " + Utf8(path) + ": " + error.message());
    }
}

Arguments ParseArguments(const std::vector<std::string>& args, std::size_t first, const std::vector<std::string>& known) {
    Arguments out;
    bool file = false;
    for (std::size_t i = first; i < args.size(); ++i) {
        if (args[i].starts_with("--")) {
            if (std::ranges::find(known, args[i]) == known.end()) throw UsageError{"unknown option " + args[i]};
            if (i + 1 >= args.size()) throw UsageError{args[i] + " needs a value"};
            out.options[args[i]] = args[i + 1];
            ++i;
        } else if (file) {
            throw UsageError{"one input file at a time"};
        } else {
            out.input = FromUtf8(args[i]);
            file = true;
        }
    }
    if (!file) throw UsageError{"no input file given"};
    return out;
}

}  // namespace uzp::uv
