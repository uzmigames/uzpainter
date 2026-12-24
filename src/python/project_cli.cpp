#include "python/project_cli.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <exception>
#include <filesystem>
#include <optional>

#include "evaluator/production_sources.h"
#include "python/bindings.h"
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

constexpr const char* kReviewUsage =
    "usage: UzPainter.exe review <file.uzp> --out <dir> [--maps <dir>] [--id-map <id.png>] [--names <names.json>]\n"
    "                     [--accepted <ranges.json>] [--texture-set <name>] [--layers on|off]\n";
constexpr const char* kPaintUsage =
    "usage: UzPainter.exe paint <plan.json> --out <file.uzp> [--only <name>[,<name>...]] [--maps <dir>] [--size <texels>]\n";
constexpr const char* kRecolorUsage = "usage: UzPainter.exe recolor <file.uzp> --palette <palette.json> --out <new.uzp>\n";
constexpr const char* kUpdateUsage =
    "usage: UzPainter.exe update <file.uzp> --out <new.uzp> [--maps <dir>] [--size <texels>] [--against <dir>]\n"
    "                     [--names <names.json>]\n";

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
/// `--size`, of the maps of `--maps`.
std::optional<int> Size(const uv::Arguments& given) {
    const std::optional<std::string> text = Given(given, "--size");
    if (!text) return std::nullopt;
    int size = 0;
    const auto [end, error] = std::from_chars(text->data(), text->data() + text->size(), size);
    if (error != std::errc() || end != text->data() + text->size()) throw uv::UsageError{"--size is a number of texels"};
    if (!given.options.contains("--maps")) throw uv::UsageError{"--size is the size of the --maps"};
    return size;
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
    if (const std::optional<std::string> name = Given(given, "--texture-set")) {
        const auto set = std::ranges::find(project->texture_sets, *name, &core::TextureSet::name);
        if (set == project->texture_sets.end()) throw core::ValueError("no texture set named '" + *name + "'");
        request.texture_set = set->id;
        request.stack = set->stacks.front().id;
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
        opengl = project->settings.normal_map_format == core::NormalMapFormat::OpenGL;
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

json::Object PaintPlanOf(const uv::Arguments& given) {
    PaintRequest request;
    request.plan = given.input;
    request.project = Needed(given, "--out");
    request.maps = File(given, "--maps");
    if (const std::optional<std::string> names = Given(given, "--only")) {
        for (std::size_t at = 0; at <= names->size();) {
            const std::size_t end = std::min(names->find(',', at), names->size());
            if (end == at) throw uv::UsageError{"--only names regions or glows of the plan, separated by commas"};
            request.only.push_back(names->substr(at, end - at));
            at = end + 1;
        }
    }
    request.size = Size(given);
    return Paint(request);
}

struct Verb {
    const char* name;
    std::vector<std::string> options;
    const char* usage;
    json::Object (*run)(const uv::Arguments&);
};
const std::array<Verb, 4>& Verbs() {
    static const std::array<Verb, 4> kVerbs{Verb{"paint", {"--out", "--only", "--maps", "--size"}, kPaintUsage, &PaintPlanOf},
                                            Verb{"review", {"--out", "--maps", "--id-map", "--names", "--accepted", "--texture-set", "--layers"}, kReviewUsage, &Review},
                                            Verb{"recolor", {"--palette", "--out"}, kRecolorUsage, &Recolor},
                                            Verb{"update", {"--out", "--maps", "--size", "--against", "--names"}, kUpdateUsage, &Update}};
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
