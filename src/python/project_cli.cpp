#include "python/project_cli.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <exception>
#include <filesystem>
#include <optional>

#include "bake/bake_plan.h"
#include "evaluator/production_sources.h"
#include "python/bindings.h"
#include "python/layer_maps.h"
#include "python/paint_plan.h"
#include "python/palette.h"
#include "python/review.h"
#include "python/session.h"
#include "uv/files.h"
#include "uzp_core/document/nodes.h"
#include "uzp_core/types/errors.h"

namespace uzp::python {

namespace {

namespace json = core::json;

constexpr const char* kBakeUsage = "usage: UzPainter.exe bake <plan.json> --out <dir> [--size <texels>] [--gpu-backend dx12|vulkan]\n";
constexpr const char* kReviewUsage =
    "usage: UzPainter.exe review <file.uzp> --out <dir> [--maps <dir>] [--id-map <id.png>] [--names <names.json>]\n"
    "                     [--accepted <ranges.json>] [--texture-set <name>] [--layers on|off]\n";
constexpr const char* kPaintUsage =
    "usage: UzPainter.exe paint <plan.json> --out <file.uzp> [--only <name>[,<name>...]] [--maps <dir>] [--size <texels>]\n"
    "                     [--normal opengl|directx]\n";
constexpr const char* kMapsUsage =
    "usage: UzPainter.exe maps <file.uzp> --out <dir> [--size <texels>] [--normal opengl|directx] [--texture-set <name>]\n"
    "                     [--layer <name>[,<name>...]]\n";
constexpr const char* kRecolorUsage = "usage: UzPainter.exe recolor <file.uzp> --palette <palette.json> --out <new.uzp>\n";
constexpr const char* kUpdateUsage =
    "usage: UzPainter.exe update <file.uzp> --out <new.uzp> [--maps <dir>] [--size <texels>] [--against <dir>]\n"
    "                     [--names <names.json>] [--normal opengl|directx]\n";

std::optional<std::string> Given(const uv::Arguments& given, const char* name) {
    const auto found = given.options.find(name);
    return found == given.options.end() ? std::nullopt : std::optional(found->second);
}
std::filesystem::path Needed(const uv::Arguments& given, const char* name) {
    const std::optional<std::string> text = Given(given, name);
    if (!text) throw uv::UsageError{std::string(name) + " is needed"};
    return uv::FromUtf8(*text);
}
std::optional<std::filesystem::path> File(const uv::Arguments& given, const char* name) {
    const std::optional<std::string> text = Given(given, name);
    return text ? std::optional(uv::FromUtf8(*text)) : std::nullopt;
}
/// `--size`, of the maps of `maps`.
std::optional<int> Size(const uv::Arguments& given, const char* maps = "--maps") {
    const std::optional<std::string> text = Given(given, "--size");
    if (!text) return std::nullopt;
    int size = 0;
    const auto [end, error] = std::from_chars(text->data(), text->data() + text->size(), size);
    if (error != std::errc() || end != text->data() + text->size()) throw uv::UsageError{"--size is a number of texels"};
    if (!given.options.contains(maps)) throw uv::UsageError{std::string("--size is the size of the ") + maps};
    return size;
}
/// `--normal`, the format of the Normal map of `maps`.
std::optional<core::NormalMapFormat> Normal(const uv::Arguments& given, const char* maps = "--maps") {
    const std::optional<std::string> text = Given(given, "--normal");
    if (!text) return std::nullopt;
    if (*text != "opengl" && *text != "directx") throw uv::UsageError{"--normal is opengl or directx, not " + *text};
    if (!given.options.contains(maps)) throw uv::UsageError{std::string("--normal is the format of the ") + maps};
    return *text == "opengl" ? core::NormalMapFormat::OpenGL : core::NormalMapFormat::DirectX;
}
/// The names `option` lists, separated by commas.
std::vector<std::string> Names(const uv::Arguments& given, const char* option) {
    std::vector<std::string> out;
    const std::optional<std::string> names = Given(given, option);
    if (!names) return out;
    for (std::size_t at = 0; at <= names->size();) {
        const std::size_t end = std::min(names->find(',', at), names->size());
        if (end == at) throw uv::UsageError{std::string(option) + " lists names, separated by commas"};
        out.push_back(names->substr(at, end - at));
        at = end + 1;
    }
    return out;
}
/// The texture set `--texture-set` names; the active one without it.
const core::TextureSet& SetOf(const uv::Arguments& given, const core::Project& project, core::Id active) {
    const std::optional<std::string> name = Given(given, "--texture-set");
    const auto set = std::ranges::find_if(project.texture_sets, [&](const core::TextureSet& each) { return name ? each.name == *name : each.id == active; });
    if (set == project.texture_sets.end()) throw core::ValueError(name ? "no texture set named '" + *name + "'" : "the project has no texture set");
    return *set;
}

/// The project of a verb, closed at its end.
class Opened {
public:
    explicit Opened(const std::filesystem::path& file) { Session::Get().Open(file); }
    ~Opened() {
        try {
            Session::Get().Close();
        } catch (const std::exception&) {  // The process ends: nothing is left to do with it.
        }
    }
    Opened(const Opened&) = delete;
    Opened& operator=(const Opened&) = delete;
};

json::Object Review(const uv::Arguments& given) {
    ReviewRequest request;
    request.out = Needed(given, "--out");
    request.maps = File(given, "--maps");
    request.id_map = File(given, "--id-map");
    if (const auto names = File(given, "--names")) request.names = RegionNames(json::Parse(uv::ReadFile(*names)));
    if (const auto accepted = File(given, "--accepted")) request.accepted = review::ParseAccepted(json::Parse(uv::ReadFile(*accepted)));
    const std::string layers = Given(given, "--layers").value_or("on");
    if (layers != "on" && layers != "off") throw uv::UsageError{"--layers is on or off, not " + layers};
    request.layers = layers == "on";
    const Opened opened(given.input);
    const std::shared_ptr<OpenProject> open = Session::Get().Current();
    const auto project = Session::Get().ReadProjectOf(open);
    request.texture_set = open->active_set;
    request.stack = open->active_stack;
    if (given.options.contains("--texture-set")) {
        const core::TextureSet& set = SetOf(given, *project, open->active_set);
        request.texture_set = set.id;
        request.stack = set.stacks.front().id;
    }
    return ReviewPaint(request);
}

json::Object Recolor(const uv::Arguments& given) {
    namespace fs = std::filesystem;
    const fs::path palette = Needed(given, "--palette"), out = Needed(given, "--out");
    if (fs::exists(out)) throw core::ValueError(uv::Utf8(out) + " exists: a variant is a new file");
    const json::Value document = json::Parse(uv::ReadFile(palette));
    PalettePlan plan;
    {
        const Opened source(given.input);
        const std::shared_ptr<OpenProject> open = Session::Get().Current();
        plan = PlanPalette(document, palette.parent_path(), *Session::Get().ReadProjectOf(open), *open->store);
        Session::Get().SaveAsCopy(out);
    }
    try {
        const Opened variant(out);
        const std::shared_ptr<OpenProject> open = Session::Get().Current();
        Session::Get().Mutate("layerstack.apply_palette", {{"palette", document}},
                              [&](core::Edit& edit) { ApplyPalette(edit, *open->store, plan); });
        Session::Get().Save(store::SaveMode::incremental);
    } catch (...) {
        std::error_code ignored;
        fs::remove(out, ignored);
        throw;
    }
    json::Object report = plan.report;
    report["project"] = uv::Utf8(out);
    return report;
}

/// An own mask of an older version, in the stack of a layer.
struct OldMask {
    core::Id uid = core::kNoId;
    std::string from, to;
};

json::Object Update(const uv::Arguments& given) {
    namespace fs = std::filesystem;
    const fs::path out = Needed(given, "--out");
    const std::optional<fs::path> maps = File(given, "--maps"), against = File(given, "--against"), names = File(given, "--names");
    const std::optional<core::NormalMapFormat> normal = Normal(given);
    std::optional<int> size = Size(given);
    if (against && !maps) throw uv::UsageError{"--against compares the --maps with the ones of that folder"};
    if (names && !against) throw uv::UsageError{"--names names the regions of --against"};
    if (size && !IsSide(*size)) throw core::ValueError("--size must be a power of two from 128 to 8192");
    if (fs::exists(out)) throw core::ValueError(uv::Utf8(out) + " exists: an updated paint is a new file");
    std::vector<review::Region> regions;
    if (names) regions = RegionNames(json::Parse(uv::ReadFile(*names)));

    std::vector<OldMask> masks;
    json::Array updated;
    std::vector<std::string> sets;
    bool opengl = true;
    {
        const Opened source(given.input);
        const auto project = Session::Get().ReadProjectOf(Session::Get().Current());
        opengl = normal.value_or(project->settings.normal_map_format) == core::NormalMapFormat::OpenGL;
        for (const core::TextureSet& set : project->texture_sets) {
            sets.push_back(set.name);
            if (!size) size = set.resolution.width;
        }
        core::ForEachNode(*project, [&](const core::NodeVisit& visit) {
            if (visit.effect == nullptr || !visit.effect->procedural) return;
            const evaluator::ProductionMask* newer = evaluator::NewerProductionMask(visit.effect->procedural->asset);
            if (newer == nullptr) return;
            const core::Layer* layer = core::FindLayer(*project, visit.owner);
            masks.push_back({visit.effect->uid, visit.effect->procedural->asset, newer->Asset()});
            updated.push_back(json::Object{{"layer", layer != nullptr ? layer->name : std::string()},
                                           {"uid", static_cast<std::int64_t>(visit.owner)},
                                           {"from", masks.back().from},
                                           {"to", masks.back().to}});
        });
        if (!masks.empty()) Session::Get().SaveAsCopy(out);
    }
    json::Object report{{"schema", "uzpainter/update-report/1"}, {"updated", std::move(updated)}, {"project", nullptr}};
    if (masks.empty()) return report;  // the paint is of this version: there is nothing to write
    try {
        const Opened copy(out);
        Session::Get().Mutate("layerstack.update_own_masks", {{"masks", report["updated"]}}, [&](core::Edit& edit) {
            for (const OldMask& mask : masks) {
                core::Effect& effect = EditEffect(edit, mask.uid);
                effect.procedural->asset = mask.to;
                if (effect.preset_ref && effect.preset_ref->asset == mask.from) effect.preset_ref->asset = mask.to;
            }
        });
        Session::Get().Save(store::SaveMode::incremental);
    } catch (...) {
        std::error_code ignored;
        fs::remove(out, ignored);
        throw;
    }
    report["project"] = uv::Utf8(out);
    if (maps) report["maps"] = ExportGameMaps(fs::absolute(out), sets, opengl, fs::absolute(*maps), *size);
    if (against) {
        const Opened copy(out);
        report["changed"] = CompareFolders(*against, *maps, regions);
    }
    return report;
}

json::Object BakePlanOf(const uv::Arguments& given) {
    bake::BakePlanRequest request{given.input, Needed(given, "--out"), {}};
    if (const std::optional<int> size = Size(given, "--out")) request.size = static_cast<std::uint32_t>(std::max(*size, 0));
    if (const std::optional<std::string> name = Given(given, "--gpu-backend")) {
        const std::optional<render::Backend> backend = render::ParseBackend(*name);
        if (!backend) throw uv::UsageError{"--gpu-backend is dx12 or vulkan, not " + *name};
        request.backend = *backend;
    }
    return bake::BakeFromPlan(request);
}

json::Object PaintPlanOf(const uv::Arguments& given) {
    PaintRequest request;
    request.plan = given.input;
    request.project = Needed(given, "--out");
    request.maps = File(given, "--maps");
    request.only = Names(given, "--only");
    request.size = Size(given);
    request.normal = Normal(given);
    return Paint(request);
}

/// The maps of a saved project, which is only read; with `--layer`, those of root layers alone.
json::Object Maps(const uv::Arguments& given) {
    namespace fs = std::filesystem;
    const fs::path folder = fs::absolute(Needed(given, "--out"));
    const std::vector<std::string> layers = Names(given, "--layer");
    std::optional<core::NormalMapFormat> normal = Normal(given, "--out");
    std::optional<int> size = Size(given, "--out");
    if (size && !IsSide(*size)) throw core::ValueError("--size must be a power of two from 128 to 8192");
    json::Object report{{"schema", "uzpainter/maps-report/1"}, {"project", uv::Utf8(fs::absolute(given.input))}};
    std::vector<std::string> sets;
    {
        const Opened opened(given.input);
        const std::shared_ptr<OpenProject> open = Session::Get().Current();
        const auto project = Session::Get().ReadProjectOf(open);
        if (!normal) normal = project->settings.normal_map_format;
        const core::TextureSet& set = SetOf(given, *project, open->active_set);
        if (!size) size = set.resolution.width;
        if (!layers.empty()) {
            const core::Id stack = set.id == open->active_set ? open->active_stack : set.stacks.front().id;
            report["layers"] = ExportLayerMaps({set.id, stack, layers, *normal, folder, *size});
            return report;
        }
        if (given.options.contains("--texture-set")) sets.push_back(set.name);
        else for (const core::TextureSet& each : project->texture_sets) sets.push_back(each.name);
    }
    report["maps"] = ExportGameMaps(fs::absolute(given.input), sets, *normal == core::NormalMapFormat::OpenGL, folder, *size);
    return report;
}

struct Verb {
    const char* name;
    std::vector<std::string> options;
    const char* usage;
    json::Object (*run)(const uv::Arguments&);
};
const std::array<Verb, 6>& Verbs() {
    static const std::array<Verb, 6> kVerbs{Verb{"bake", {"--out", "--size", "--gpu-backend"}, kBakeUsage, &BakePlanOf},
                                            Verb{"paint", {"--out", "--only", "--maps", "--size", "--normal"}, kPaintUsage, &PaintPlanOf},
                                            Verb{"maps", {"--out", "--size", "--normal", "--texture-set", "--layer"}, kMapsUsage, &Maps},
                                            Verb{"review", {"--out", "--maps", "--id-map", "--names", "--accepted", "--texture-set", "--layers"}, kReviewUsage, &Review},
                                            Verb{"recolor", {"--palette", "--out"}, kRecolorUsage, &Recolor},
                                            Verb{"update", {"--out", "--maps", "--size", "--against", "--names", "--normal"}, kUpdateUsage, &Update}};
    return kVerbs;
}

}  // namespace

bool IsProjectCommand(std::string_view verb) {
    return std::ranges::any_of(Verbs(), [verb](const Verb& known) { return verb == known.name; });
}

int RunProjectCommand(const std::vector<std::string>& args, std::FILE* out, std::FILE* err) {
    const Verb& verb = *std::ranges::find_if(Verbs(), [&args](const Verb& known) { return args[0] == known.name; });
    try {
        std::fprintf(out, "%s\n", json::WriteCanonical(verb.run(uv::ParseArguments(args, 1, verb.options))).c_str());
        return 0;
    } catch (const uv::UsageError& e) {
        std::fprintf(err, "%s\n%s", e.message.c_str(), verb.usage);
        return 2;
    } catch (const std::exception& e) {
        std::fprintf(err, "%s: %s\n", args[0].c_str(), e.what());
        return 1;
    }
}

}  // namespace uzp::python
