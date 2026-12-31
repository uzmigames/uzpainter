#include "detail/cli.h"

#include <algorithm>
#include <exception>

#include "detail/detail.h"
#include "uv/files.h"

namespace uzp::detail {

bool IsDetailCommand(std::string_view verb) { return verb == "detail"; }

int RunDetailCommand(const std::vector<std::string>& args, std::FILE* out, std::FILE* err) {
    try {
        // The plan is the input file of the command, and is given by name.
        std::vector<std::string> rest = args;
        const auto plan = std::ranges::find(rest, "--plan");
        if (plan == rest.end()) throw uv::UsageError{"--plan is needed"};
        rest.erase(plan);
        const uv::Arguments given = uv::ParseArguments(rest, 1, {"--out"});
        const auto folder = given.options.find("--out");
        if (folder == given.options.end()) throw uv::UsageError{"--out is needed"};
        std::fprintf(out, "%s\n", core::json::WriteCanonical(MakeDetail({given.input, uv::FromUtf8(folder->second)})).c_str());
        return 0;
    } catch (const uv::UsageError& e) {
        std::fprintf(err, "%s\nusage: UzPainter.exe detail --plan <plan.json> --out <dir>\n", e.message.c_str());
        return 2;
    } catch (const std::exception& e) {
        std::fprintf(err, "%s\n", core::json::WriteCanonical(core::json::Object{{"error", std::string(e.what())}}).c_str());
        return 1;
    }
}

}  // namespace uzp::detail
