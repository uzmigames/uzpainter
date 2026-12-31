#include "surface/cli.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <exception>
#include <limits>
#include <sstream>

#include "surface/merge.h"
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

constexpr const char* kMergeUsage = "usage: UzPainter.exe merge <plan.json> --out <dir> [--variant <name>]\n";

constexpr const char* kIdMapUsage =
    "usage: UzPainter.exe id-map <mesh.fbx|glb|obj> --id <id.png> --out <dir> [--legend <legend.json>] [--smallest <square centimetres>]\n"
    "                     [--fill <colour,colour,...>] [--smooth <centimetres>]\n"
    "                     [--boxes <boxes.json> --high <mesh.fbx|glb|obj> --labels <labels.npy>]\n"
    "                     [--material <name>] [--unit-cm <centimetres>] [--high-unit-cm <centimetres>]\n";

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

core::json::Object IdMap(const std::vector<std::string>& args) {
    const uv::Arguments given = uv::ParseArguments(args, 1, {"--id", "--out", "--legend", "--smallest", "--fill", "--smooth", "--boxes", "--high", "--labels",
                                                             "--material", "--unit-cm", "--high-unit-cm"});
    IdMapFiles files;
    files.mesh = given.input;
    files.map = uv::FromUtf8(Needed(given, "--id"));
    files.out = uv::FromUtf8(Needed(given, "--out"));
    files.legend = File(given, "--legend");
    files.boxes = File(given, "--boxes");
    files.high = File(given, "--high");
    files.labels = File(given, "--labels");
    files.material = Given(given, "--material");
    files.smallest_cm2 = NumberOf<double>(given, "--smallest").value_or(files.smallest_cm2);
    files.smooth_cm = NumberOf<double>(given, "--smooth").value_or(files.smooth_cm);
    files.unit_cm = NumberOf<double>(given, "--unit-cm");
    files.high_unit_cm = NumberOf<double>(given, "--high-unit-cm");
    std::istringstream names(Given(given, "--fill").value_or(""));
    for (std::string name; std::getline(names, name, ',');) files.fill.push_back(name);
    return CheckIdMap(files);
}

core::json::Object Merged(const std::vector<std::string>& args) {
    const uv::Arguments given = uv::ParseArguments(args, 1, {"--out", "--variant"});
    return MergeMaps({.plan = given.input, .out = uv::FromUtf8(Needed(given, "--out")), .variant = Given(given, "--variant")});
}

struct Verb {
    const char* name;
    const char* usage;
    core::json::Object (*run)(const std::vector<std::string>&);
    bool json_errors = false;  ///< a refusal is one line of JSON, for the program that called
};
constexpr std::array<Verb, 4> kVerbs{{{"masks", kMasksUsage, Masks},
                                      {"transfer", kTransferUsage, Transferred},
                                      {"merge", kMergeUsage, Merged, true},
                                      {"id-map", kIdMapUsage, IdMap}}};

}  // namespace

bool IsSurfaceCommand(std::string_view verb) {
    return std::ranges::any_of(kVerbs, [&](const Verb& known) { return verb == known.name; });
}

int RunSurfaceCommand(const std::vector<std::string>& args, std::FILE* out, std::FILE* err) {
    const Verb& verb = *std::ranges::find_if(kVerbs, [&](const Verb& known) { return args[0] == known.name; });
    try {
        std::fprintf(out, "%s\n", core::json::WriteCanonical(verb.run(args)).c_str());
        return 0;
    } catch (const uv::UsageError& e) {
        std::fprintf(err, "%s\n%s", e.message.c_str(), verb.usage);
        return 2;
    } catch (const std::exception& e) {
        if (verb.json_errors) {
            std::fprintf(err, "%s\n", core::json::WriteCanonical(core::json::Object{{"error", std::string(e.what())}}).c_str());
        } else {
            std::fprintf(err, "%s: %s\n", args[0].c_str(), e.what());
        }
        return 1;
    }
}

}  // namespace uzp::surface
