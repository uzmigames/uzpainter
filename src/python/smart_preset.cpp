// Portable smart presets and `apply_smart` (smart_preset.h).

#include "python/smart_preset.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <functional>
#include <utility>

#include "evaluator/production_sources.h"
#include "evaluator/support.h"
#include "evaluator/surface_raster.h"
#include "export/publish.h"
#include "mesh/reload.h"
#include "procedural/snapshot_source.h"
#include "python/bindings.h"
#include "python/edits.h"
#include "python/errors.h"
#include "python/session.h"
#include "python/stack_sync.h"
#include "uzp_core/document/nodes.h"
#include "uzp_core/manifest/manifest.h"
#include "uzp_core/manifest/sha256.h"
#include "uzp_core/naming/naming.h"
#include "uzp_core/types/errors.h"
#include "uzp_core/types/resource_url.h"

namespace uzp::python {

namespace {

namespace fs = std::filesystem;
namespace files = exporter::publish_detail;
using core::ChannelType;
using core::json::Array;
using core::json::Object;
using core::json::Value;

[[noreturn]] void Invalid(const std::string& message) { throw core::ValueError(message); }

// ── JSON ────────────────────────────────────────────────────────────────────────────────────────

const Value* Member(const Object& object, std::string_view key) {
    const auto it = object.find(key);
    return it == object.end() || it->second.IsNull() ? nullptr : &it->second;
}

template <typename T>
const T& Need(const Object& object, std::string_view key, const std::string& where) {
    const Value* value = Member(object, key);
    const T* typed = value == nullptr ? nullptr : std::get_if<T>(&value->data);
    if (typed == nullptr) Invalid(where + ": '" + std::string(key) + "' is missing or of another type");
    return *typed;
}

double Number(const Value& value, const std::string& where) {
    if (value.IsInt()) return static_cast<double>(std::get<std::int64_t>(value.data));
    if (value.IsDouble()) return std::get<double>(value.data);
    Invalid(where + " must be a number");
}

std::optional<double> OptionalNumber(const Object& object, std::string_view key, const std::string& where) {
    const Value* value = Member(object, key);
    if (value == nullptr) return std::nullopt;
    return Number(*value, where + ": '" + std::string(key) + "'");
}

template <typename E>
E Named(const std::string& name, const std::string& where) {
    const std::optional<E> member = core::FromString<E>(name);
    if (!member) Invalid(where + ": '" + name + "' is not a known member");
    return *member;
}

// ── Walking a preset ────────────────────────────────────────────────────────────────────────────

using OnLayer = std::function<void(core::Layer&)>;
using OnEffect = std::function<void(core::Effect&)>;
using OnSource = std::function<void(core::Source&)>;

void Walk(core::Layer& layer, const OnLayer& on_layer, const OnEffect& on_effect) {
    on_layer(layer);
    for (core::Effect& effect : layer.content_effects) on_effect(effect);
    if (layer.mask) {
        for (core::Effect& effect : layer.mask->effects) on_effect(effect);
    }
    for (core::Layer& child : layer.children) Walk(child, on_layer, on_effect);
}

/// Every node, in tree order.
void Walk(SmartPreset& preset, const OnLayer& on_layer, const OnEffect& on_effect) {
    if (preset.group) Walk(*preset.group, on_layer, on_effect);
    for (core::Effect& effect : preset.effects) on_effect(effect);
}

/// Every fill of the preset.
void Fills(SmartPreset& preset, const std::function<void(core::FillContent&)>& call) {
    Walk(preset, [&](core::Layer& layer) { if (layer.fill) call(*layer.fill); },
         [&](core::Effect& effect) { if (effect.fill) call(*effect.fill); });
}

void Sources(core::FillContent& fill, const OnSource& call) {
    for (auto& [channel, source] : fill.sources) call(source);
    if (fill.mono_source) call(*fill.mono_source);
    if (fill.material_source) call(*fill.material_source);
}

/// Every procedural reference of the preset.
void Procedurals(SmartPreset& preset, const std::function<void(core::ProceduralRef&)>& call) {
    const auto fill = [&](std::optional<core::FillContent>& content) {
        if (!content) return;
        Sources(*content, [&](core::Source& source) {
            if (auto* procedural = std::get_if<core::ProceduralSource>(&source.value)) call(procedural->ref);
        });
    };
    Walk(preset, [&](core::Layer& layer) { fill(layer.fill); },
         [&](core::Effect& effect) {
             fill(effect.fill);
             if (effect.procedural) call(*effect.procedural);
         });
}

/// Every resource the preset binds: its SHA-256 and, for a binding that has one, its entry name.
void Bindings(SmartPreset& preset, const std::function<void(const std::string&, const std::optional<std::string>&)>& call) {
    Fills(preset, [&](core::FillContent& fill) {
        Sources(fill, [&](core::Source& source) {
            if (const auto* bitmap = std::get_if<core::BitmapSource>(&source.value)) call(bitmap->resource.sha256, bitmap->resource.alias);
            if (const auto* vector = std::get_if<core::VectorSource>(&source.value)) call(vector->resource.sha256, vector->resource.alias);
            if (const auto* font = std::get_if<core::FontSource>(&source.value)) call(font->resource.sha256, font->resource.alias);
        });
    });
    Procedurals(preset, [&](core::ProceduralRef& ref) {
        for (const auto& [input, binding] : ref.image_inputs) call(binding.sha256, binding.alias);
        for (const auto& [input, source] : ref.input_sources) {
            if (!source.bitmap_sha256.empty()) call(source.bitmap_sha256, std::nullopt);
        }
    });
    Walk(preset, [](core::Layer&) {}, [&](core::Effect& effect) {
        const Value* map = effect.color_selection ? Member(*effect.color_selection, "id_mask") : nullptr;
        if (map != nullptr && map->IsString()) call(std::get<std::string>(map->data), std::nullopt);
    });
}

/// Gives every node a new id from `next`, in tree order, and rebinds the references between them;
/// `ValueError` for one to a node outside the preset. Returns the new ids.
std::vector<core::Id> Renumber(SmartPreset& preset, const std::function<core::Id()>& next) {
    std::map<core::Id, core::Id> renamed;
    std::vector<core::Id> ids;
    const auto rename = [&](core::Id& uid) {
        const core::Id id = next();
        renamed[uid] = id;
        ids.push_back(id);
        uid = id;
    };
    Walk(preset, [&](core::Layer& layer) { rename(layer.uid); }, [&](core::Effect& effect) { rename(effect.uid); });
    const auto rebind = [&](core::Id& target) {
        const auto found = renamed.find(target);
        if (found == renamed.end()) {
            Invalid("a smart preset cannot reference node " + std::to_string(target) + ", which is outside it");
        }
        target = found->second;
    };
    Fills(preset, [&](core::FillContent& fill) {
        Sources(fill, [&](core::Source& source) {
            if (auto* reference = std::get_if<core::ReferenceSource>(&source.value)) rebind(reference->anchor);
        });
    });
    Walk(preset, [&](core::Layer& layer) { if (layer.instance_source != core::kNoId) rebind(layer.instance_source); },
         [](core::Effect&) {});
    return ids;
}

bool HasTriplanar(SmartPreset& preset) {
    bool found = false;
    Fills(preset, [&](core::FillContent& fill) { found = found || fill.projection.mode == core::ProjectionMode::Triplanar; });
    return found;
}

/// The channels the active content writes.
std::set<ChannelType> ActiveChannels(SmartPreset& preset) {
    std::set<ChannelType> channels;
    Fills(preset, [&](core::FillContent& fill) { channels.insert(fill.active_channels.begin(), fill.active_channels.end()); });
    Walk(preset, [](core::Layer&) {}, [&](core::Effect& effect) {
        channels.insert(effect.active_channels.begin(), effect.active_channels.end());
        if (effect.levels && effect.levels->affected_channel) channels.insert(*effect.levels->affected_channel);
    });
    return channels;
}

std::set<std::string> Assets(SmartPreset& preset) {
    std::set<std::string> assets;
    Procedurals(preset, [&](core::ProceduralRef& ref) { assets.insert(ref.asset); });
    return assets;
}

/// The longest side of the project's mesh, in centimetres.
double ExtentCm(const core::Project& project, store::ProjectStore& store) {
    const mesh::ImportResult imported =
        mesh::RederiveMesh(project, [&store](const std::string& sha256) { return store.ReadResource(sha256); });
    return evaluator::LongestSide(imported.mesh) * imported.mesh.units.scale_to_internal;
}

// ── Files ───────────────────────────────────────────────────────────────────────────────────────

void Written(const render::Result<void>& result) {
    if (!result) throw ApiError("RuntimeError", result.error().Describe());
}

/// `resources/<sha256>.<ext>`: named by the content alone, so a recipe cannot point elsewhere.
fs::path ResourceFileName(const std::string& sha256, const std::string& mime) {
    static const std::map<std::string, const char*, std::less<>> extensions{
        {"image/png", ".png"}, {"image/x-exr", ".exr"}, {"image/jpeg", ".jpg"}, {"image/tiff", ".tif"}, {"image/svg+xml", ".svg"}};
    const auto extension = extensions.find(mime);
    return fs::path("resources") / (sha256 + (extension == extensions.end() ? ".bin" : extension->second));
}

bool IsSha256(const std::string& text) {
    return text.size() == 64 && std::all_of(text.begin(), text.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

std::string Slug(const std::string& name) {
    std::string id;
    for (const char c : name) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x80 && std::isalnum(u) != 0) {
            id += static_cast<char>(std::tolower(u));
        } else if (!id.empty() && id.back() != '_') {
            id += '_';
        }
    }
    while (!id.empty() && id.back() == '_') id.pop_back();
    if (id.empty()) Invalid("a smart preset needs a name with a letter or a digit, not '" + name + "'");
    return id;
}

/// The files an earlier preset of `folder` names, or none when its recipe does not read.
std::set<fs::path> EarlierFiles(const fs::path& folder) {
    std::set<fs::path> named;
    const std::optional<std::string> text = files::ReadBytes(folder / kSmartPresetFile);
    if (!text) return named;
    try {
        const Value document = core::json::Parse(*text);
        for (const Value& item : Need<Array>(std::get<Object>(document.data), "resources", "")) {
            const Object& entry = std::get<Object>(item.data);
            const std::string& sha256 = Need<std::string>(entry, "sha256", "");
            if (IsSha256(sha256)) named.insert(ResourceFileName(sha256, Need<std::string>(entry, "mime", "")));
        }
    } catch (const core::json::ParseError&) {
    } catch (const core::ValueError&) {
    } catch (const std::bad_variant_access&) {
    }
    return named;
}

// ── Insertion ───────────────────────────────────────────────────────────────────────────────────

/// The first procedural asset a node of the project uses, or empty.
std::string AssetOf(const NodeInfo& info) {
    if (info.effect != nullptr && info.effect->procedural) return info.effect->procedural->asset;
    const std::optional<core::FillContent>& fill = info.layer != nullptr ? info.layer->fill : info.effect->fill;
    std::string asset;
    if (fill) {
        core::FillContent content = *fill;
        Sources(content, [&](core::Source& source) {
            const auto* procedural = std::get_if<core::ProceduralSource>(&source.value);
            if (asset.empty() && procedural != nullptr) asset = procedural->ref.asset;
        });
    }
    return asset;
}

/// `UnsupportedProcedural` for the first of the `nodes` whose asset the project cannot evaluate. What
/// else it does not support is the support check of the commit (`evaluator::RequireSupported`).
void RequireServed(const core::Project& project, store::ProjectStore& store, const std::vector<core::Id>& nodes) {
    const procedural::SnapshotSourceProvider procedurals(store, project);
    const bool deferred = Session::Get().TransactionOpen();
    for (const core::Id uid : nodes) {
        const NodeInfo info = Resolve(project, uid);
        const std::string asset = AssetOf(info);
        if (asset.empty()) continue;
        if (const auto gap = evaluator::NodeGap(project, uid, {}, &procedurals, deferred)) {
            ThrowUnsupportedProcedural("'" + (info.layer != nullptr ? info.layer->name : info.effect->name) + "' uses " + asset +
                                           ", which a project of the profile " + project.versions.evaluator_profile +
                                           " cannot evaluate: " + gap->feature + " is a release gap (" + gap->owner + ")",
                                       asset, gap->feature);
        }
    }
}

/// Whether an effect inserted at `position` lands in a mask stack.
bool InMaskStack(const core::Project& project, const core::InsertPosition& position) {
    switch (position.kind) {
        case core::InsertPosition::Kind::TopOfStack: return false;
        case core::InsertPosition::Kind::InsideNode: return position.node_stack == core::NodeStack::Mask;
        case core::InsertPosition::Kind::AboveNode:
        case core::InsertPosition::Kind::BelowNode: return Resolve(project, position.node).in_mask();
    }
    return false;
}

std::string Joined(const std::vector<std::string>& names) {
    std::string text;
    for (const std::string& name : names) text += (text.empty() ? "" : ", ") + name;
    return text;
}

/// The key of `layer` when it is an open slot.
std::optional<std::string> SlotOf(const core::Layer& layer) {
    constexpr std::string_view kOpening = "[slot ";
    const std::size_t end = layer.name.find(']');
    if (!layer.name.starts_with(kOpening) || end == std::string::npos || end == kOpening.size()) return std::nullopt;
    if (!layer.mask || !layer.mask->effects.empty() || layer.mask->background != core::MaskBackground::Black) return std::nullopt;
    return layer.name.substr(kOpening.size(), end - kOpening.size());
}

/// What the target must have (`requires`); drops the inert entries of the channels it lacks.
void Fit(SmartPreset& preset, const core::Project& project, const core::Stack& stack) {
    if (preset.ocio != OcioColourProfile(project)) {
        Invalid("the smart preset '" + preset.name + "' holds colours of " + (preset.ocio ? "an OCIO" : "a Legacy") +
                " project; this one is managed otherwise");
    }
    if (preset.normal_map_format && *preset.normal_map_format != project.settings.normal_map_format) {
        Invalid("the smart preset '" + preset.name + "' holds " + std::string(core::ToString(*preset.normal_map_format)) +
                " normal maps; this project reads " + std::string(core::ToString(project.settings.normal_map_format)));
    }
    std::vector<std::string> missing;
    for (const ChannelType channel : preset.channels) {
        if (!stack.channels.contains(channel)) missing.emplace_back(core::ToString(channel));
    }
    if (!missing.empty()) {
        Invalid("the stack lacks channels the smart preset '" + preset.name + "' writes: " + Joined(missing));
    }
    if (!preset.group) return;
    std::vector<core::Layer> layers{std::move(*preset.group)};
    for (std::size_t c = 0; c < core::EnumTable<ChannelType>::names.size(); ++c) {
        const auto channel = static_cast<ChannelType>(c);
        if (!stack.channels.contains(channel)) StripChannel(layers, channel);
    }
    preset.group = std::move(layers.front());
}

}  // namespace

// ── The preset ──────────────────────────────────────────────────────────────────────────────────

std::string SmartPreset::Asset() const {
    return core::FormatAssetUrl({kind == core::PresetKind::smart_material ? "smart-material" : "smart-mask", id, version});
}

namespace {

/// `root` or `effects`, as the recipe holds them.
void PutNodes(Object& document, const SmartPreset& preset) {
    if (preset.group) {
        document["root"] = core::LayerToJson(*preset.group);
        return;
    }
    Array effects;
    for (const core::Effect& effect : preset.effects) effects.push_back(core::EffectToJson(effect, true));
    document["effects"] = std::move(effects);
}

}  // namespace

std::string SmartPreset::Digest() const {
    Object document{{"kind", std::string(core::ToString(kind))}};
    PutNodes(document, *this);
    return core::Sha256Hex(core::json::WriteCanonical(document));
}

Object ExportSmartPreset(const core::Project& project, store::ProjectStore& store, core::Id uid, const fs::path& folder,
                         const SmartExportOptions& options) {
    const NodeInfo info = Resolve(project, uid);
    if (info.layer == nullptr) Invalid("node " + std::to_string(uid) + " is not a layer");
    const core::Layer& layer = *info.layer;
    SmartPreset preset;
    preset.kind = options.kind;
    preset.name = options.name.value_or(layer.name);
    preset.id = Slug(preset.name);
    preset.version = options.version;
    core::ParseAssetUrl(preset.Asset());  // the version's characters
    if (options.kind == core::PresetKind::smart_material) {
        if (layer.kind != core::LayerKind::group) Invalid("only a group is exported as a smart material, not '" + layer.name + "'");
        preset.group = layer;
        preset.group->preset_ref.reset();
    } else {
        if (!layer.mask || layer.mask->effects.empty()) Invalid("'" + layer.name + "' has no mask effect to export as a smart mask");
        preset.effects = layer.mask->effects;
        // The provenance of an earlier smart mask goes; one of UzPainter's own masks names itself.
        for (core::Effect& effect : preset.effects) {
            if (effect.preset_ref && !(effect.procedural && effect.procedural->asset == effect.preset_ref->asset)) effect.preset_ref.reset();
        }
    }
    const auto painted = [](const std::string& name) { Invalid("a smart preset cannot carry the painted planes of '" + name + "'"); };
    Walk(preset,
         [&](core::Layer& node) {
             if (node.paint && (!node.paint->planes.empty() || node.paint->mono_plane)) painted(node.name);
             if (!(node.geometry_mask == core::GeometryMask{})) {
                 Invalid("a smart preset cannot carry the geometry mask of '" + node.name + "': it names parts of this mesh");
             }
         },
         [&](core::Effect& node) {
             if (node.paint && (!node.paint->planes.empty() || node.paint->mono_plane)) painted(node.name);
         });
    core::Id last = core::kNoId;
    Renumber(preset, [&last] { return ++last; });

    preset.evaluator_profile = project.versions.evaluator_profile;
    preset.ocio = OcioColourProfile(project);
    preset.channels = ActiveChannels(preset);
    Fills(preset, [&](core::FillContent& fill) {
        const auto normal = fill.sources.find(ChannelType::Normal);
        if (normal != fill.sources.end() && normal->second.kind() == core::SourceKind::bitmap) {
            preset.normal_map_format = project.settings.normal_map_format;
        }
    });
    if (options.extent_cm && !(std::isfinite(*options.extent_cm) && *options.extent_cm > 0.0)) Invalid("extent_cm must be greater than 0");
    if (HasTriplanar(preset)) preset.extent_cm = options.extent_cm ? *options.extent_cm : ExtentCm(project, store);
    Bindings(preset, [&](const std::string& sha256, const std::optional<std::string>& alias) {
        const std::vector<core::ResourceMeta>& entries = project.resources.at(sha256);
        const auto named = std::find_if(entries.begin(), entries.end(), [&](const core::ResourceMeta& m) { return alias && m.name == *alias; });
        const core::ResourceMeta& meta = named == entries.end() ? entries.front() : *named;
        const Value* group = Member(meta.extra, "group");
        preset.resources.insert({sha256, meta.name, meta.mime, meta.usage, meta.color_space,
                                 group != nullptr && group->IsString() ? std::optional(std::get<std::string>(group->data)) : std::nullopt});
        if (!preset.bytes.contains(sha256)) preset.bytes[sha256] = store.ReadResource(sha256);
    });

    Array channels, assets, resources, report;
    for (const ChannelType channel : preset.channels) channels.push_back(std::string(core::ToString(channel)));
    for (const std::string& asset : Assets(preset)) assets.push_back(asset);
    for (const SmartPreset::Resource& r : preset.resources) {
        Object entry{{"sha256", r.sha256}, {"size", static_cast<std::int64_t>(preset.bytes.at(r.sha256).size())}, {"name", r.name},
                     {"mime", r.mime}, {"usage", r.usage}, {"color_space", r.color_space}};
        if (r.group) entry["group"] = *r.group;
        resources.push_back(std::move(entry));
        report.push_back(Object{{"name", r.name}, {"sha256", r.sha256}});
    }
    Object needs{{"assets", assets}, {"channels", channels}, {"color_management", preset.ocio ? "ocio" : "legacy"},
                 {"evaluator_profile", preset.evaluator_profile}};
    if (preset.normal_map_format) needs["normal_map_format"] = std::string(core::ToString(*preset.normal_map_format));
    const std::string kind(core::ToString(preset.kind));
    Object document{{"schema", std::string(kSmartPresetSchema)}, {"kind", kind}, {"id", preset.id}, {"name", preset.name},
                    {"version", preset.version}, {"requires", std::move(needs)}, {"resources", std::move(resources)},
                    {"provenance", Object{{"application", std::string("UzPainter ") + kAppVersion},
                                          {"texture_set", ResolveSet(project, info.texture_set).name}, {"node", layer.name}}}};
    if (preset.extent_cm) document["extent_cm"] = *preset.extent_cm;
    PutNodes(document, preset);

    const fs::path recipe = folder / kSmartPresetFile;
    if (fs::exists(recipe) && !options.overwrite) Invalid(Utf8(recipe) + " exists: give overwrite to replace it");
    std::set<fs::path> earlier = EarlierFiles(folder);
    fs::create_directories(preset.bytes.empty() ? folder : folder / "resources");
    for (const SmartPreset::Resource& r : preset.resources) {
        const fs::path name = ResourceFileName(r.sha256, r.mime);
        earlier.erase(name);
        Written(files::WriteDurable(folder / name, preset.bytes.at(r.sha256)));
    }
    fs::path pending = recipe;
    pending += ".tmp";
    Written(files::WriteDurable(pending, core::json::WriteCanonical(document) + "\n"));
    Written(files::RenameDurable(pending, recipe));
    for (const fs::path& name : earlier) fs::remove(folder / name);

    Object result{{"path", Utf8(folder)}, {"asset", preset.Asset()}, {"digest", preset.Digest()}, {"kind", kind},
                  {"name", preset.name}, {"channels", std::move(channels)}, {"assets", std::move(assets)},
                  {"resources", std::move(report)}};
    if (preset.extent_cm) result["extent_cm"] = *preset.extent_cm;
    return result;
}

SmartPreset ReadSmartPreset(const fs::path& folder) {
    const fs::path recipe = folder / kSmartPresetFile;
    const std::string where = Utf8(recipe);
    const std::optional<std::string> text = files::ReadBytes(recipe);
    if (!text) Invalid("no smart preset: cannot read " + where);
    SmartPreset preset;
    try {
        const Value parsed = core::json::Parse(*text);
        if (!parsed.IsObject()) Invalid(where + " is not an object");
        const Object& document = std::get<Object>(parsed.data);
        if (const std::string& schema = Need<std::string>(document, "schema", where); schema != kSmartPresetSchema) {
            Invalid(where + ": the schema '" + schema + "' is not " + std::string(kSmartPresetSchema));
        }
        preset.kind = Named<core::PresetKind>(Need<std::string>(document, "kind", where), where);
        preset.id = Need<std::string>(document, "id", where);
        preset.name = Need<std::string>(document, "name", where);
        preset.version = Need<std::string>(document, "version", where);
        core::ParseAssetUrl(preset.Asset());
        const Object& needs = Need<Object>(document, "requires", where);
        preset.evaluator_profile = Need<std::string>(needs, "evaluator_profile", where);
        const std::string& colour = Need<std::string>(needs, "color_management", where);
        if (colour != "legacy" && colour != "ocio") Invalid(where + ": the colour management '" + colour + "' is unknown");
        preset.ocio = colour == "ocio";
        if (Member(needs, "normal_map_format") != nullptr) {
            preset.normal_map_format = Named<core::NormalMapFormat>(Need<std::string>(needs, "normal_map_format", where), where);
        }
        preset.extent_cm = OptionalNumber(document, "extent_cm", where);
        if (preset.kind == core::PresetKind::smart_material) {
            preset.group = core::LayerFromJson(Need<Object>(document, "root", where), "root");
            if (preset.group->kind != core::LayerKind::group) Invalid(where + ": 'root' is not a group");
        } else {
            for (const Value& effect : Need<Array>(document, "effects", where)) {
                preset.effects.push_back(core::EffectFromJson(effect, "effects[" + std::to_string(preset.effects.size()) + "]", true));
            }
            if (preset.effects.empty()) Invalid(where + ": 'effects' is empty");
        }
        preset.channels = ActiveChannels(preset);
        for (const Value& item : Need<Array>(document, "resources", where)) {
            if (!item.IsObject()) Invalid(where + ": a resource is not an object");
            const Object& entry = std::get<Object>(item.data);
            SmartPreset::Resource r{Need<std::string>(entry, "sha256", where), Need<std::string>(entry, "name", where),
                                    Need<std::string>(entry, "mime", where),   Need<std::string>(entry, "usage", where),
                                    Need<std::string>(entry, "color_space", where), std::nullopt};
            if (Member(entry, "group") != nullptr) r.group = Need<std::string>(entry, "group", where);
            if (!IsSha256(r.sha256)) Invalid(where + ": '" + r.sha256 + "' is not a SHA-256");
            const fs::path file = folder / ResourceFileName(r.sha256, r.mime);
            std::optional<std::string> bytes = files::ReadBytes(file);
            if (!bytes) Invalid("the image '" + r.name + "' of the smart preset is missing: " + Utf8(file));
            if (core::Sha256Hex(*bytes) != r.sha256) Invalid(Utf8(file) + " does not hold the bytes its name states");
            preset.bytes[r.sha256] = std::move(*bytes);
            preset.resources.insert(std::move(r));
        }
        Bindings(preset, [&](const std::string& sha256, const std::optional<std::string>&) {
            if (!preset.bytes.contains(sha256)) Invalid(where + ": 'resources' lacks " + sha256 + ", which a node binds");
        });
    } catch (const core::json::ParseError& error) {
        Invalid(where + " is not JSON: " + error.what());
    } catch (const core::ManifestError& error) {
        Invalid(where + ": " + error.what());
    }
    return preset;
}

double SmartPresetScale(const SmartPreset& preset, const core::Project& project, store::ProjectStore& store) {
    SmartPreset copy = preset;
    if (!HasTriplanar(copy)) return 1.0;
    if (!preset.extent_cm || !(*preset.extent_cm > 0.0)) {
        Invalid("the smart preset '" + preset.name + "' does not state the size of the mesh it was made on (extent_cm)");
    }
    return ExtentCm(project, store) / *preset.extent_cm;
}

std::map<std::string, std::vector<std::string>> OpenSlots(const core::Layer& layer) {
    std::map<std::string, std::vector<std::string>> out;
    core::Layer copy = layer;
    Walk(copy, [&](core::Layer& node) { if (const auto key = SlotOf(node)) out[*key].push_back(node.name); }, [](core::Effect&) {});
    return out;
}

void InsertSmartPreset(core::Edit& edit, store::ProjectStore& store, const core::InsertPosition& position,
                       const SmartPreset& source, const std::optional<std::string>& name, double triplanar_scale,
                       const SlotImages& slots) {
    const bool mask = InMaskStack(edit.project(), position);
    if (source.group && mask) Invalid("'" + source.name + "' is a smart material: it goes among layers, not in a mask stack");
    if (!source.group && !mask) Invalid("'" + source.name + "' is a smart mask: it goes in a mask stack");
    const std::map<std::string, std::vector<std::string>> open = source.group ? OpenSlots(*source.group) : std::map<std::string, std::vector<std::string>>{};
    for (const auto& [key, image] : slots) {
        if (open.contains(key)) continue;
        std::vector<std::string> keys;
        for (const auto& [each, layers] : open) keys.push_back(each);
        Invalid("'" + source.name + "' has no slot '" + key + "'" + (keys.empty() ? "" : ": it has " + Joined(keys)));
    }
    const core::NameScope scope = ScopeOf(edit.project(), position);
    if (source.group && name) {
        if (const std::optional<core::Id> found = core::ResolveName(edit.project(), scope, *name)) {
            if (core::FindNodeType(edit.project(), *found) != core::NodeType::GroupLayer) {
                Invalid("the node named '" + *name + "' (" + std::to_string(*found) + ") is not a group");
            }
            edit.returned()["node"] = static_cast<std::int64_t>(*found);
            edit.returned()["nodes"] = Array{static_cast<std::int64_t>(*found)};
            edit.returned()["created"] = false;
            return;
        }
    }
    SmartPreset preset = source;
    Fit(preset, edit.project(), ResolveStack(edit.project(), {scope.texture_set, scope.stack}));
    const core::PresetRef origin{preset.kind, preset.Asset(), {{"digest", preset.Digest()}}};
    if (triplanar_scale != 1.0) {
        Fills(preset, [&](core::FillContent& fill) {
            if (fill.projection.mode != core::ProjectionMode::Triplanar) return;
            for (double& scale : fill.projection.uv.uv_transformation.scale) scale = F32(scale * triplanar_scale);
        });
    }
    for (const SmartPreset::Resource& r : preset.resources) {
        const auto carries = [&r](const core::ResourceMeta& meta) { return meta.name == r.name; };
        const auto stored = edit.project().resources.find(r.sha256);
        const bool known = stored != edit.project().resources.end() && std::any_of(stored->second.begin(), stored->second.end(), carries);
        ImportResource(edit, store, preset.bytes.at(r.sha256), r.name, r.mime, r.usage, origin.asset);
        if (known) continue;
        std::vector<core::ResourceMeta>& entries = edit.project().resources.at(r.sha256);
        core::ResourceMeta& meta = *std::find_if(entries.begin(), entries.end(), carries);
        meta.color_space = r.color_space;
        if (r.group) meta.extra["group"] = *r.group;
    }
    std::vector<core::Id> ids = Renumber(preset, [&edit] { return edit.AllocateId(); });
    Array inserted;
    if (preset.group) {
        std::map<std::string, std::string> images;
        for (const auto& [key, image] : slots) images[key] = ImportResourceFile(edit, store, image, std::nullopt);
        Walk(*preset.group, [&](core::Layer& layer) {
            const std::optional<std::string> key = SlotOf(layer);
            if (!key || !images.contains(*key)) return;
            layer.mask->effects = ImageMask(edit, slots.at(*key).entry, images.at(*key)).effects;
            ids.push_back(layer.mask->effects.front().uid);
        }, [](core::Effect&) {});
        Array filled, still_open;
        for (const auto& [key, layers] : open) (slots.contains(key) ? filled : still_open).push_back(key);
        edit.returned()["slots"] = Object{{"filled", std::move(filled)}, {"open", std::move(still_open)}};
        preset.group->preset_ref = origin;
        if (name) preset.group->name = *name;
        inserted.push_back(static_cast<std::int64_t>(preset.group->uid));
        edit.Attach(position, std::move(*preset.group));
    } else {
        // The lowest effect goes to the position, each of the others above the one before it.
        core::InsertPosition at = position;
        for (auto effect = preset.effects.rbegin(); effect != preset.effects.rend(); ++effect) {
            if (!effect->preset_ref) effect->preset_ref = origin;
            const core::Id uid = effect->uid;
            edit.Attach(at, std::move(*effect));
            at = core::InsertPosition::Above(uid);
            inserted.push_back(static_cast<std::int64_t>(uid));
        }
    }
    RequireServed(edit.project(), store, ids);
    edit.returned()["node"] = inserted.front();
    edit.returned()["nodes"] = std::move(inserted);
    edit.returned()["created"] = true;
    if (triplanar_scale != 1.0) edit.returned()["detail_scale"] = triplanar_scale;
}

// ── apply_smart ─────────────────────────────────────────────────────────────────────────────────

namespace {

struct SmartMaskSpec {
    std::string name;
    std::string asset;
    bool grunge = false;
    double tiling = 4.0;
    Object params;
    std::optional<std::array<double, 3>> levels;
};

struct SmartLayerSpec {
    std::string name;
    std::optional<std::array<double, 3>> color;
    std::optional<double> rough, height;
    double op = 1.0;
    std::optional<core::BlendingMode> blend;
    std::optional<SmartMaskSpec> mask;
};

SmartMaskSpec ReadMask(const Object& given, const std::string& where) {
    SmartMaskSpec mask;
    mask.name = Need<std::string>(given, "name", where);
    const std::string& type = Need<std::string>(given, "type", where);
    if (type == "smart_mask") {
        for (const evaluator::ProductionMask& own : evaluator::ProductionMasks()) {
            if (own.replaces == mask.name) {
                mask.asset = core::FormatAssetUrl({std::string(evaluator::kProductionMaskFamily), std::string(own.id), "1"});
            }
        }
    } else if (type == "grunge") {
        mask.grunge = true;
        if (const std::string_view own = evaluator::ProductionGrungeFor(mask.name); !own.empty()) {
            mask.asset = core::FormatAssetUrl({std::string(evaluator::kProductionGrungeFamily), std::string(own), "1"});
        }
        mask.tiling = OptionalNumber(given, "tiling", where).value_or(mask.tiling);
        if (Member(given, "params") != nullptr) mask.params = Need<Object>(given, "params", where);
    } else {
        Invalid(where + ": the mask type '" + type + "' is neither smart_mask nor grunge");
    }
    if (mask.asset.empty()) {
        ThrowUnsupportedProcedural(where + ": UzPainter has no " + (mask.grunge ? "grunge" : "smart mask") + " of its own for '" + mask.name + "'",
                                   mask.name, "no own asset");
    }
    if (Member(given, "levels") != nullptr) {
        const Array& levels = Need<Array>(given, "levels", where);
        if (levels.size() != 2 && levels.size() != 3) Invalid(where + ": 'levels' is [in_min, in_max, gamma]");
        mask.levels = {Number(levels[0], where), Number(levels[1], where), levels.size() == 3 ? Number(levels[2], where) : 1.0};
    }
    return mask;
}

std::vector<SmartLayerSpec> ReadConfig(const Object& config) {
    std::vector<SmartLayerSpec> layers;
    for (const Value& item : Need<Array>(config, "layers", "apply_smart")) {
        const std::string where = "apply_smart: layers[" + std::to_string(layers.size()) + "]";
        if (!item.IsObject()) Invalid(where + " must be an object");
        const Object& given = std::get<Object>(item.data);
        SmartLayerSpec layer;
        layer.name = Need<std::string>(given, "name", where);
        if (Member(given, "color") != nullptr) {
            const Array& color = Need<Array>(given, "color", where);
            if (color.size() != 3) Invalid(where + ": 'color' is [r, g, b], sRGB 0-255");
            layer.color.emplace();
            for (std::size_t c = 0; c < 3; ++c) (*layer.color)[c] = Number(color[c], where + ": 'color'") / 255.0;
        }
        layer.rough = OptionalNumber(given, "rough", where);
        layer.height = OptionalNumber(given, "height", where);
        layer.op = OptionalNumber(given, "op", where).value_or(1.0);
        if (Member(given, "blend") != nullptr) layer.blend = Named<core::BlendingMode>(Need<std::string>(given, "blend", where), where);
        if (Member(given, "mask") != nullptr) layer.mask = ReadMask(Need<Object>(given, "mask", where), where + ".mask");
        layers.push_back(std::move(layer));
    }
    return layers;
}

}  // namespace

Object ApplySmart(core::Edit& edit, store::ProjectStore& store, const Object& config, core::Id texture_set, core::Id stack_id) {
    const std::vector<SmartLayerSpec> layers = ReadConfig(config);
    const StackHandle handle{texture_set, stack_id};
    const std::map<ChannelType, core::Channel> channels = ResolveStack(edit.project(), handle).channels;
    const auto uid_of = [](core::Id uid) { return static_cast<std::int64_t>(uid); };
    Array deleted, report, roots;
    std::vector<core::Id> old;
    for (const core::Layer& layer : ResolveStack(edit.project(), handle).root_layers) {
        if (layer.name.starts_with("SM ") || layer.name == "Layer 1") old.push_back(layer.uid);
    }
    for (const core::Id uid : old) {
        RemoveNode(edit.project(), uid);
        deleted.push_back(uid_of(uid));
    }
    const std::vector<core::Layer>& others = ResolveStack(edit.project(), handle).root_layers;
    core::InsertPosition position = others.empty() ? core::InsertPosition::FromStack(texture_set, stack_id)
                                                   : core::InsertPosition::Below(others.back().uid);
    std::vector<core::Id> created;
    for (const SmartLayerSpec& spec : layers) {
        const core::Id uid = edit.Insert(position, core::NodeType::FillLayer, "SM " + spec.name);
        InsertDefaults(edit, uid, true);
        position = core::InsertPosition::Above(uid);
        created.push_back(uid);
        const auto write = [&](ChannelType channel, const std::array<double, 3>& rgb, const char* space) {
            if (!channels.contains(channel)) {
                Invalid("apply_smart: '" + spec.name + "' writes " + std::string(core::ToString(channel)) + ", which the stack lacks");
            }
            const core::UniformColorSource colour = StoredUniformColour(edit.project(), uid, channel, rgb, space);
            core::Layer& layer = EditLayer(edit, uid);
            layer.fill->active_channels.insert(channel);
            layer.fill->sources[channel] = core::Source{colour};
            layer.blending[channel].opacity = F32(spec.op);
        };
        const auto grey = [](double v) { return std::array<double, 3>{v, v, v}; };
        if (spec.color) write(ChannelType::BaseColor, *spec.color, "sRGB");
        if (spec.rough) write(ChannelType::SpecularRoughness, grey(*spec.rough), "Raw");
        if (spec.height) write(ChannelType::Height, grey(*spec.height), "Raw");
        if (spec.blend && spec.color) EditLayer(edit, uid).blending[ChannelType::BaseColor].mode = *spec.blend;
        Object entry{{"name", "SM " + spec.name}, {"uid", uid_of(uid)}};
        if (spec.mask) {
            EditLayer(edit, uid).mask = core::Mask{core::MaskBackground::Black, true, {}, {}, {}};
            const core::InsertPosition top = core::InsertPosition::Inside(uid, core::NodeStack::Mask);
            core::ProceduralRef ref;
            ref.asset = spec.mask->asset;
            ref.params = spec.mask->params;
            const core::NodeType type = spec.mask->grunge ? core::NodeType::FillEffect : core::NodeType::GeneratorEffect;
            const core::Id source = edit.Insert(top, type, spec.mask->grunge ? DefaultName(type) : spec.mask->name);
            created.push_back(source);
            core::Effect& effect = EditEffect(edit, source);
            if (spec.mask->grunge) {
                effect.fill->mono_source = core::Source{core::ProceduralSource{ref}};
                effect.fill->projection.mode = core::ProjectionMode::Triplanar;
                effect.fill->projection.uv.uv_transformation.scale = {F32(spec.mask->tiling), F32(spec.mask->tiling)};
            } else {
                effect.procedural = ref;
                effect.preset_ref = core::PresetRef{core::PresetKind::smart_mask, ref.asset, {}};
            }
            entry[spec.mask->grunge ? "grunge" : "smart_mask"] = spec.mask->name;
            if (spec.mask->levels) {
                const auto [low, high, gamma] = *spec.mask->levels;
                const core::Id levels = edit.Insert(top, core::NodeType::LevelsEffect, DefaultName(core::NodeType::LevelsEffect));
                created.push_back(levels);
                core::LevelsParams params;
                params.components = {Component(low, high, gamma, 0.0, 1.0, true)};
                EditEffect(edit, levels).levels = std::move(params);
            }
        }
        report.push_back(std::move(entry));
    }
    RequireServed(edit.project(), store, created);
    for (const core::Layer& layer : ResolveStack(edit.project(), handle).root_layers) roots.push_back(layer.name);
    return Object{{"deleted", std::move(deleted)}, {"layers", std::move(report)}, {"roots", std::move(roots)}};
}

}  // namespace uzp::python
