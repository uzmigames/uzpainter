#include "eyes/cli.h"

#include <charconv>
#include <exception>

#include "eyes/eye.h"
#include "uv/files.h"

namespace uzp::eyes {

bool IsEyeCommand(std::string_view verb) { return verb == "eye"; }

int RunEyeCommand(const std::vector<std::string>& args, std::FILE* out, std::FILE* err) {
    try {
        const uv::Arguments given = uv::ParseArguments(args, 1, {"--out", "--size"});
        const auto folder = given.options.find("--out"), size = given.options.find("--size");
        if (folder == given.options.end()) throw uv::UsageError{"--out is needed"};
        EyeFiles files{.settings = given.input, .out = uv::FromUtf8(folder->second)};
        if (size != given.options.end()) {
            const std::string& text = size->second;
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), files.size);
            if (error != std::errc{} || end != text.data() + text.size()) throw uv::UsageError{"--size must be a whole number"};
        }
        std::fprintf(out, "%s\n", core::json::WriteCanonical(MakeEye(files)).c_str());
        return 0;
    } catch (const uv::UsageError& e) {
        std::fprintf(err, "%s\nusage: UzPainter.exe eye <settings.json> --out <dir> [--size 256|512|1024|2048]\n", e.message.c_str());
        return 2;
    } catch (const std::exception& e) {
        std::fprintf(err, "%s\n", core::json::WriteCanonical(core::json::Object{{"error", std::string(e.what())}}).c_str());
        return 1;
    }
}

}  // namespace uzp::eyes
