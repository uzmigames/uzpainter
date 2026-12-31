#pragma once

// Project templates (docs/architecture/03-project-model.md §2, 04-layer-stack-and-compositing.md
// §2 step 1): the channel set, the `ChannelFormat` of each channel and the stack base value of
// each channel, per template shipped with the reference program 12.1.0 and for the project created
// with no template ("default"), plus the base values of channels added to a stack afterwards
// ("channel-defaults"). Authored by UzmiGames in `assets/templates/*.json`, each entry with a
// provenance record (`src/evaluator/EVALUATOR.md` §3); checked against the private Tier 0
// captures in a local run on the owner's machine (tests/evaluator/test_compositor_tile_dag.py).
//
// A base value is a float32 constant per component: the value an empty channel evaluates to and
// the backdrop of the first layer. It is not a stored code of the channel: the reference program's
// empty channels export values that no channel code produces (the BaseColor of the shipped
// templates, the flat normal float32(127/255) of an RGB16F Normal channel).

#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "render/backend.h"
#include "uzp_core/manifest/json.h"
#include "uzp_core/types/enums.h"
#include "uzp_core/types/project.h"

namespace uzp::evaluator {

/// The template file schema.
inline constexpr std::string_view kTemplateSchema = "uzpainter/template/1";
/// The id of the project created with no template.
inline constexpr std::string_view kDefaultTemplateId = "default";
/// The id of the channel-defaults table.
inline constexpr std::string_view kChannelDefaultsId = "channel-defaults";

/// A project's colour management as a channel default can be restricted to it: legacy (mode empty
/// or "legacy"), OCIO with the reference program's shipped config, or anything else, which is never
/// legacy.
enum class ColourDomain { Legacy, ReferenceOcio, Unknown };

[[nodiscard]] ColourDomain ColourDomainOf(const core::ColorManagement& colour);

struct TemplateChannel {
    core::ChannelType type = core::ChannelType::BaseColor;
    /// Absent in a channel-defaults entry that applies to any format; present in one that applies
    /// to that format only (its base is recorded on that format alone; the type may have one such
    /// entry per format).
    std::optional<core::ChannelFormat> format;
    /// Empty means all projects; a non-empty list restricts an added-channel default to the
    /// templates whose empty-channel exports establish it.
    std::vector<std::string> projectTemplates;
    /// Present on a channel default restricted to projects of that colour management
    /// (`colour_management`: "legacy", or "ocio" for the reference program's pinned shipped
    /// configuration); absent means any.
    std::optional<ColourDomain> colourManagement;
    std::array<float, 3> base{0.0f, 0.0f, 0.0f};
    /// "observed", "fitted", "inferred" or "unobserved" (EVALUATOR.md §3).
    std::string baseProvenance;
    core::json::Object provenanceRecord;
};

struct ProjectTemplate {
    std::string id;
    std::string name;
    /// The shipped `.spt` path the template reproduces; absent for "default" and the defaults.
    std::optional<std::string> referenceTemplate;
    /// The texture set resolution a project created from the template gets when its settings name
    /// none (the reference program's template capture); absent = the project default, 1024.
    std::optional<int> defaultResolution;
    bool channelDefaults = false;
    std::vector<TemplateChannel> channels;
    core::json::Object provenance;

    [[nodiscard]] const TemplateChannel* Find(core::ChannelType type) const;
    /// The stack channels a project created from this template starts with.
    [[nodiscard]] std::map<core::ChannelType, core::Channel> StackChannels() const;
};

class TemplateLibrary {
public:
    /// Reads every `*.json` of `directory`. Throws `core::ManifestError` (the JSON path in the
    /// message) for a malformed file, a duplicate id, a missing "default" template or a missing
    /// channel-defaults table.
    static TemplateLibrary Load(const std::filesystem::path& directory);
    /// `assets/templates` beside the running executable.
    [[nodiscard]] static std::filesystem::path DefaultDirectory();

    [[nodiscard]] const ProjectTemplate* Find(std::string_view id) const;
    [[nodiscard]] std::vector<std::string> Ids() const;
    [[nodiscard]] const ProjectTemplate& ChannelDefaults() const { return defaults_; }

    /// The entry giving the base value of channel `type` stored as `format` in a stack created
    /// from `templateId`: the template's entry when it lists the channel, else the channel default
    /// for any format or for `format`, within its optional project_templates scope (none for a
    /// format-restricted default when `format` is unknown) and its optional colour management
    /// scope: a default restricted to one is skipped for a project of another `colour`, and
    /// refused when `colour` is not given. `evaluator:unknown_template` or
    /// `evaluator:missing_base_value` otherwise.
    [[nodiscard]] render::Result<const TemplateChannel*> BaseChannel(
        std::string_view templateId, core::ChannelType type,
        std::optional<core::ChannelFormat> format = std::nullopt,
        std::optional<ColourDomain> colour = std::nullopt) const;
    /// The base value of that entry (BaseChannel).
    [[nodiscard]] render::Result<std::array<float, 3>> BaseValue(
        std::string_view templateId, core::ChannelType type,
        std::optional<core::ChannelFormat> format = std::nullopt,
        std::optional<ColourDomain> colour = std::nullopt) const;
    /// The first entry of channel `type` anywhere: the channel defaults whatever their scope, then
    /// the templates in id order. Null when none lists it.
    [[nodiscard]] const TemplateChannel* AnyChannel(core::ChannelType type) const;

private:
    std::map<std::string, ProjectTemplate, std::less<>> templates_;
    ProjectTemplate defaults_;
};

/// `BaseChannel` for a stack of `project` created from `templateId`. In a legacy production project
/// (profile.h, decision 433) a channel no entry covers takes `AnyChannel` instead of failing.
[[nodiscard]] render::Result<const TemplateChannel*> ProjectBaseChannel(
    const TemplateLibrary& templates, const core::Project& project, std::string_view templateId,
    core::ChannelType type, core::ChannelFormat format);

/// Parses one template document (the public form of `assets/templates/*.json`). Throws
/// `core::ManifestError`.
[[nodiscard]] ProjectTemplate ParseTemplate(const core::json::Value& document, std::string_view path);

}  // namespace uzp::evaluator
