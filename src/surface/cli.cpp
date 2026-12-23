#include "surface/cli.h"

#include <charconv>
#include <exception>
#include <limits>

#include "surface/tools.h"
#include "uv/files.h"

namespace uzp::surface {

namespace {

constexpr const char* kMasksUsage =
    "usage: UzPainter.exe masks <mesh.fbx|glb|obj> --recipe <masks.json> --out <dir> [--parts <parts.json>] [--id <id.png>]\n"
    "                     [--high <mesh.fbx|glb|obj>] [--maps <dir>] [--material <name>] [--size <texels>] [--padding <texels>]\n"
    "                     [--unit-cm <centimetres>] [--high-unit-cm <centimetres>]\n";
constexpr const char* kTransferUsage =
    "usage: UzPainter.exe transfer <mesh.fbx|glb|obj> --from <painted mesh> --maps <dir> --out <dir>\n"
    "                     [--normal-format opengl|directx] [--within <centimetres>] [--size <texels>] [--padding <texels>]\n"
    "                     [--material <name>] [--from-material <name>] [--unit-cm <centimetres>] [--from-unit-cm <centimetres>]\n";

std::optional<std::string> Given(const uv::Arguments& given, const char* name) {
    const auto found = given.options.find(name);
    return found == given.options.end() ? std::nullopt : std::optional(found->second);
}
std::string Needed(const uv::Arguments& given, const char* name) {
    const std::optional<std::string> text = Given(given, name);
    if (!text) throw uv::UsageError{std::string(name) + " is needed"};
    return *text;
}
std::optional<std::filesystem::path> File(const uv::Arguments& given, const char* name) {
    const std::optional<std::string> text = Given(given, name);
    return text ? std::optional(uv::FromUtf8(*text)) : std::nullopt;
}

template <typename Number>
std::optional<Number> NumberOf(const uv::Arguments& given, const char* name) {
    const std::optional<std::string> text = Given(given, name);
    if (!text) return std::nullopt;
    Number out{};
    const auto [end, error] = std::from_chars(text->data(), text->data() + text->size(), out);
    if (error != std::errc{} || end != text->data() + text->size()) {
        throw uv::UsageError{std::string(name) + " must be a " + (std::numeric_limits<Number>::is_integer ? "whole number" : "number")};
    }
    return out;
}

core::json::Object Masks(const std::vector<std::string>& args) {
    const uv::Arguments given = uv::ParseArguments(args, 1, {"--recipe", "--out", "--parts", "--id", "--high", "--maps", "--material", "--size", "--padding",
                                                             "--unit-cm", "--high-unit-cm"});
    MaskFiles files;
    files.mesh = given.input;
    const std::filesystem::path recipe = uv::FromUtf8(Needed(given, "--recipe"));
    files.out = uv::FromUtf8(Needed(given, "--out"));
    files.parts = File(given, "--parts");
    files.id = File(given, "--id");
    files.high = File(given, "--high");
    files.maps = File(given, "--maps");
    files.material = Given(given, "--material");
    files.unit_cm = NumberOf<double>(given, "--unit-cm");
    files.high_unit_cm = NumberOf<double>(given, "--high-unit-cm");
    files.size = NumberOf<std::uint32_t>(given, "--size").value_or(files.size);
    files.padding = NumberOf<std::uint32_t>(given, "--padding").value_or(files.padding);
    files.recipe = uv::ReadFile(recipe);
    return MakeMasks(files);
}

core::json::Object Transferred(const std::vector<std::string>& args) {
    const uv::Arguments given = uv::ParseArguments(args, 1, {"--from", "--maps", "--out", "--normal-format", "--within", "--size", "--padding",
                                                             "--material", "--from-material", "--unit-cm", "--from-unit-cm"});
    TransferFiles files;
    files.to = given.input;
    files.from = uv::FromUtf8(Needed(given, "--from"));
    files.maps = uv::FromUtf8(Needed(given, "--maps"));
    files.out = uv::FromUtf8(Needed(given, "--out"));
    files.normal_format = Given(given, "--normal-format");
    files.within_cm = NumberOf<double>(given, "--within");
    files.size = NumberOf<std::uint32_t>(given, "--size").value_or(files.size);
    files.padding = NumberOf<std::uint32_t>(given, "--padding").value_or(files.padding);
    files.to_material = Given(given, "--material");
    files.from_material = Given(given, "--from-material");
    files.to_unit_cm = NumberOf<double>(given, "--unit-cm");
    files.from_unit_cm = NumberOf<double>(given, "--from-unit-cm");
    return TransferMaps(files);
}

}  // namespace

bool IsSurfaceCommand(std::string_view verb) { return verb == "masks" || verb == "transfer"; }

int RunSurfaceCommand(const std::vector<std::string>& args, std::FILE* out, std::FILE* err) {
    const bool masks = args[0] == "masks";
    try {
        std::fprintf(out, "%s\n", core::json::WriteCanonical(masks ? Masks(args) : Transferred(args)).c_str());
        return 0;
    } catch (const uv::UsageError& e) {
        std::fprintf(err, "%s\n%s", e.message.c_str(), masks ? kMasksUsage : kTransferUsage);
        return 2;
    } catch (const std::exception& e) {
        std::fprintf(err, "%s: %s\n", args[0].c_str(), e.what());
        return 1;
    }
}

}  // namespace uzp::surface
