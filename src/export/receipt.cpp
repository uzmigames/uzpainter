#include "export/receipt.h"

#include "evaluator/dag.h"
#include "evaluator/evaluate.h"
#include "evaluator/support.h"
#include "export/guards.h"
#include "export/padding.h"
#include "export/write.h"
#include "uzp_core/document/nodes.h"
#include "uzp_core/manifest/recipe.h"
#include "uzp_core/manifest/sha256.h"
#include "uzp_core/types/errors.h"
#include "uzp_core/types/receipt.h"

#include <algorithm>
#include <filesystem>
#include <map>
#include <optional>

namespace uzp::exporter {

namespace {

namespace json = core::json;
using evaluator::DagLayer;
using evaluator::DagList;
using evaluator::DagSource;
using evaluator::DiagnosticSource;

/// The gap of a normal derivative routed to RGBA8 (decision 316): the file keeps Z's sign in B, but
/// UzEngine's fixed G-buffer path reconstructs a non-negative Z from X and Y
/// (`docs/analysis/reviews/assets3d-pipeline-astra-review.md` C09).
constexpr std::string_view kRoutedNormalGap =
    "the normal map holds negative-Z texels and is stored as RGBA8, which keeps Z's sign in B (decision 316); a "
    "consumer that reconstructs Z from X and Y (UzEngine's fixed G-buffer path) still loses it: its binding is "
    "accepted by phase3.3_uze-consumer-fixture";

/// The gap of every DDS derivative (08-export.md §4, decision 322): UE 5.6 documents DDS 2D import,
/// not BC pass-through through cooking, so the DDS is compact interchange until the Unreal consumer
/// fixture records whether the engine re-encodes it.
constexpr std::string_view kDdsCookGap =
    "UE 5.6 documents DDS 2D import, not BC pass-through through cooking: the DDS is compact interchange, and "
    "whether the engine re-encodes it on cook is recorded by the Unreal consumer fixture "
    "(phase3.2_unreal-ue56-packed-preset item 3.3)";

std::string BitDepthOf(const PlannedFile& file) {
    return file.parameters ? std::string(BitDepthName(file.parameters->bitDepth)) : std::string();
}

/// Assets3D's `map_format.bit_depth` (8, 16 or 32).
int ManifestBitDepth(BitDepth depth) {
    switch (depth) {
        case BitDepth::u8: return 8;
        case BitDepth::u16:
        case BitDepth::f16: return 16;
        case BitDepth::f32: return 32;
    }
    return 0;
}

/// The channel mapping of a written file (its encoded layout `layout`: a dropped all-opaque alpha
/// is not a channel of the file). Each channel of an image file also states its `transfer`: `sRGB`
/// for a channel its PNG writes sRGB-encoded (`SrgbEncodedChannels`), `linear` otherwise.
json::Array ChannelsJson(const core::Project& project, const PlannedFile& file, FileLayout layout, bool statistics) {
    const std::vector<bool> encoded = SrgbEncodedChannels(project, file);
    json::Array channels;
    for (size_t i = 0; i < file.channels.size(); ++i) {
        const PlannedChannel& c = file.channels[i];
        if (c.dest == ChannelLetter::A && layout != file.layout) continue;
        json::Object channel{{"dest_channel", std::string(ChannelLetterName(c.dest))},
                             {"src_channel", std::string(ChannelLetterName(c.src))},
                             {"src_map_type", std::string(SourceTypeName(c.source.type))},
                             {"src_map_name", c.source.name}};
        if (!statistics) channel["transfer"] = encoded[i] ? "sRGB" : "linear";
        channels.push_back(std::move(channel));
    }
    return channels;
}

/// What the image file `file` holds (its encoded layout `layout`): `sRGB` when every colour
/// channel (all but A) is written sRGB-encoded, `linear` when none is, `mixed` otherwise (an L8
/// BaseColor's RGB file holds sRGB, linear, sRGB: decision 204). Only a PNG writes sRGB-encoded
/// values (decision 126); its OpenEXR files hold the linear value.
std::string ColourSpaceOf(const core::Project& project, const PlannedFile& file) {
    const std::vector<bool> encoded = SrgbEncodedChannels(project, file);
    size_t colour = 0;
    size_t srgb = 0;
    for (size_t c = 0; c < file.channels.size(); ++c) {
        if (file.channels[c].dest == ChannelLetter::A) continue;
        ++colour;
        if (encoded[c]) ++srgb;
    }
    if (srgb == 0) return "linear";
    return srgb == colour ? "sRGB" : "mixed";
}

/// A key of Assets3D's manifest `files` (`^[a-z0-9][a-z0-9_-]*$`) for `text`, unique in `used`.
std::string ManifestKey(std::string_view text, std::set<std::string>& used) {
    std::string key;
    for (const char c : text) {
        const char lower = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        const bool keep =
            (lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9') || lower == '_' || lower == '-';
        key.push_back(keep ? lower : '-');
    }
    if (key.empty() || key.front() == '_' || key.front() == '-') key.insert(key.begin(), 'f');
    std::string unique = key;
    for (int n = 2; used.contains(unique); ++n) unique = key + "-" + std::to_string(n);
    used.insert(unique);
    return unique;
}

json::Object Sha256Field(const std::optional<std::string>& value, bool verified) {
    return json::Object{{"algorithm", "sha256"},
                        {"value", value ? json::Value(*value) : json::Value(nullptr)},
                        {"verification", verified ? "verified" : "not-verified"}};
}

json::Value NormalJson(const std::optional<evaluator::NormalTag>& tag) {
    if (!tag) return nullptr;
    json::Value relief = nullptr;
    if (tag->relief) {
        relief = json::Object{{"revision", tag->relief->revision},
                              {"height_hash", tag->relief->heightHash},
                              {"method", std::string(core::ToString(tag->relief->method))}};
    }
    return json::Object{{"role", std::string(core::ToString(tag->role))}, {"relief", std::move(relief)}};
}

json::Array ConsumerGaps(const PlannedFile& file) {
    json::Array gaps;
    for (const PlannedChannel& channel : file.channels) {
        if (channel.source.type == SourceType::documentMap &&
            channel.source.channel == core::ChannelType::SpecularWeight) {
            gaps.push_back(json::Object{{"channel", "SpecularWeight"}, {"gap", std::string(kSpecularWeightGap)}});
            break;
        }
    }
    return gaps;
}

/// The imported mesh's file name (its import report's source name), when it has one.
std::optional<std::string> MeshFileName(const core::Project& project) {
    if (!project.mesh) return std::nullopt;
    const auto source = project.mesh->import_report.find("source");
    if (source == project.mesh->import_report.end() || !source->second.IsObject()) return std::nullopt;
    const json::Object& o = std::get<json::Object>(source->second.data);
    const auto name = o.find("name");
    if (name == o.end() || !name->second.IsString()) return std::nullopt;
    const std::string& text = std::get<std::string>(name->second.data);
    return IsDeliveryPath(text) ? std::optional<std::string>(text) : std::nullopt;
}

// ── Resources read ──────────────────────────────────────────────────────────

struct ResourceWalk {
    std::set<std::string> hashes;
    bool geometry = false;
    std::map<std::string, json::Object> snapshots;
    /// The raster sources and the bitmaps, by the node that holds them, and the channel count of the
    /// tile each is read into.
    struct Use {
        core::Id node;
        DagSource source;
        uint32_t channels;
    };
    std::vector<Use> uses;
    /// The own Blur effects of the masks.
    std::set<core::Id> blurs;
    uint32_t channels = 1;

    void Source(core::Id node, const std::optional<DagSource>& source, uint32_t tileChannels) {
        if (source && source->kind == DagSource::Kind::Bitmap) {
            hashes.insert(source->sha256);
            uses.push_back({node, *source, tileChannels});
        }
        if (source && source->kind == DagSource::Kind::Raster) {
            for (std::string& hash : source->raster->Resources()) hashes.insert(std::move(hash));
            if (!source->raster->material.empty()) geometry = true;
            uses.push_back({node, *source, tileChannels});
        }
        if (source && source->kind == DagSource::Kind::Procedural && source->procedural) {
            snapshots[source->procedural->signature] = source->procedural->provenance;
            geometry = true;
        }
    }
    void Effects(const std::vector<evaluator::DagEffect>& effects, uint32_t tileChannels) {
        for (const evaluator::DagEffect& effect : effects) {
            Source(effect.uid, effect.source, tileChannels);
            if (effect.kind == evaluator::DagEffect::Kind::Blur) blurs.insert(effect.uid);
        }
    }
    void Layer(const DagLayer& layer) {
        if (layer.maskStack) {
            Effects(layer.maskStack->effects, 1);
            if (layer.maskStack->geometry) geometry = true;
        }
        Source(layer.uid, layer.source, channels);
        Effects(layer.effects, channels);
        if (layer.group) List(*layer.group);
    }
    void Channel(const evaluator::ChannelDag& dag) {
        channels = dag.tileFormat.channels;
        List(dag.root);
    }
    void List(const DagList& list) {
        for (const DagLayer& layer : list.layers) Layer(layer);
    }
};

/// The layers from a root layer of `layers` to `uid`, outermost first.
bool PathTo(const std::vector<core::Layer>& layers, core::Id uid, std::vector<core::Id>& path) {
    for (const core::Layer& layer : layers) {
        path.push_back(layer.uid);
        if (layer.uid == uid || PathTo(layer.children, uid, path)) return true;
        path.pop_back();
    }
    return false;
}

}  // namespace

bool IsDeliveryPath(std::string_view path) {
    if (path.empty() || path.front() == '/' || path.find('\\') != std::string_view::npos ||
        path.find(':') != std::string_view::npos) {
        return false;
    }
    size_t start = 0;
    while (start <= path.size()) {
        const size_t end = std::min(path.find('/', start), path.size());
        const std::string_view part = path.substr(start, end - start);
        if (part.empty() || part == "." || part == "..") return false;
        start = end + 1;
    }
    return true;
}

namespace {

/// Every source the files of `plan` read.
render::Result<ResourceWalk> WalkPlan(const core::Project& project, const ExportPlan& plan,
                                      const evaluator::TemplateLibrary& templates, std::string_view templateId,
                                      const evaluator::IProceduralSourceProvider* procedurals) {
    ResourceWalk walk;
    std::set<std::tuple<core::Id, core::Id, core::ChannelType>> walked;
    const auto channel = [&](const PlannedFile& file, core::ChannelType type) -> render::Result<void> {
        if (!walked.insert({file.textureSetId, file.stackId, type}).second) return {};
        render::Result<evaluator::ChannelDag> dag =
            evaluator::BuildDag(project, file.textureSetId, file.stackId, type, templates, templateId, procedurals);
        if (!dag) return render::Unexpected(dag.error());
        walk.Channel(*dag);
        return {};
    };
    const auto normals = [&](const PlannedFile& file) -> render::Result<void> {
        const core::Stack* stack = core::FindStack(project, file.textureSetId, file.stackId);
        for (const core::ChannelType type : {core::ChannelType::Height, core::ChannelType::Normal}) {
            if (stack == nullptr || !stack->channels.contains(type)) continue;
            render::Result<void> read = channel(file, type);
            if (!read) return read;
        }
        return {};
    };
    const auto map = [&](const PlannedFile& file, const evaluator::DiagnosticMapId& id) -> render::Result<void> {
        return id.kind == evaluator::DiagnosticMapId::Kind::Channel ? channel(file, id.channel) : normals(file);
    };
    const auto meshMap = [&](const PlannedFile& file, core::MeshMapUsage usage) {
        for (const core::TextureSet& set : project.texture_sets) {
            if (set.id != file.textureSetId) continue;
            if (const auto binding = set.mesh_maps.find(usage); binding != set.mesh_maps.end()) {
                walk.hashes.insert(binding->second.resource);
            }
        }
    };
    // The masks of a diagnostic's material and of every group enclosing it.
    const auto materialMasks = [&](const PlannedFile& file, core::Id material) -> render::Result<void> {
        const core::Stack* stack = core::FindStack(project, file.textureSetId, file.stackId);
        std::vector<core::Id> path;
        if (stack == nullptr || stack->channels.empty() || !PathTo(stack->root_layers, material, path)) return {};
        render::Result<evaluator::ChannelDag> frame = evaluator::BuildDag(
            project, file.textureSetId, file.stackId, stack->channels.begin()->first, templates, templateId, procedurals);
        if (!frame) return render::Unexpected(frame.error());
        for (const core::Id uid : path) {
            render::Result<DagLayer> layer = evaluator::BuildLayerMask(project, *frame, uid);
            if (!layer) return render::Unexpected(layer.error());
            walk.Layer(*layer);
        }
        return {};
    };
    for (const PlannedFile& file : plan.files) {
        // The UV coverage of the padding, and of the island check of a combined virtual normal.
        if (file.layout != FileLayout::Statistics || ReadsCombinedNormal(file)) walk.geometry = true;
        for (const PlannedChannel& planned : file.channels) {
            const PlannedSource& s = planned.source;
            render::Result<void> read{};
            switch (s.type) {
                case SourceType::documentMap: read = channel(file, *s.channel); break;
                case SourceType::virtualMap: read = normals(file); break;
                case SourceType::meshMap: meshMap(file, *s.meshMap); break;
                case SourceType::defaultMap: break;
                case SourceType::diagnosticMap: {
                    const DiagnosticSource& d = *s.diagnostic;
                    switch (d.kind) {
                        case DiagnosticSource::Kind::Isolated:
                        case DiagnosticSource::Kind::Contribution: read = map(file, d.map); break;
                        case DiagnosticSource::Kind::RegionStats:
                            read = map(file, d.map);
                            if (read) read = materialMasks(file, d.node);
                            break;
                        case DiagnosticSource::Kind::MaterialMask: read = materialMasks(file, d.node); break;
                        case DiagnosticSource::Kind::MaterialView:
                        case DiagnosticSource::Kind::MaterialLeaks:
                            read = materialMasks(file, d.node);
                            if (!read) break;
                            if (d.view == evaluator::MaterialViewKind::ID) {
                                meshMap(file, core::MeshMapUsage::ID);
                            } else {
                                read = channel(file, evaluator::MaterialViewChannel(d.view));
                            }
                            break;
                    }
                    break;
                }
            }
            if (!read) return render::Unexpected(read.error());
        }
    }
    if (walk.geometry) {
        // The texturing mesh: its file and the files it reads beside it (a glTF's buffers).
        for (const std::string& hash : core::MeshResourceHashes(project)) walk.hashes.insert(hash);
    }
    return walk;
}

/// The resolution of the texture set that holds `node`'s stack.
std::optional<evaluator::TileGrid> GridOf(const core::Project& project, core::Id node) {
    std::optional<evaluator::TileGrid> grid;
    core::ForEachNode(project, [&](const core::NodeVisit& visit) {
        const core::Id uid = visit.layer != nullptr ? visit.layer->uid : visit.effect->uid;
        if (uid != node) return;
        for (const core::TextureSet& set : project.texture_sets) {
            if (set.id != visit.texture_set) continue;
            grid = evaluator::TileGrid{static_cast<uint32_t>(set.resolution.width),
                                       static_cast<uint32_t>(set.resolution.height)};
        }
    });
    return grid;
}

}  // namespace

render::Result<std::set<std::string>> ReadResourceHashes(const core::Project& project, const ExportPlan& plan,
                                                         const evaluator::TemplateLibrary& templates,
                                                         std::string_view templateId,
                                                                       const evaluator::IProceduralSourceProvider* procedurals,
                                                                       core::json::Array* snapshots) {
    render::Result<ResourceWalk> walk = WalkPlan(project, plan, templates, templateId, procedurals);
    if (!walk) return render::Unexpected(walk.error());
    if (snapshots) {
        snapshots->clear();
        for (const auto& [signature, provenance] : walk->snapshots) {
            (void)signature;
            snapshots->emplace_back(provenance);
        }
    }
    return std::move(walk->hashes);
}

render::Result<json::Array> UncertifiedUses(const core::Project& project, const ExportPlan& plan,
                                            const evaluator::TemplateLibrary& templates, const SourceInputs& inputs) {
    if (!evaluator::IsProductionProfile(project.versions.evaluator_profile)) return json::Array{};
    render::Result<ResourceWalk> walk = WalkPlan(project, plan, templates, inputs.templateId, inputs.procedurals.get());
    if (!walk) return render::Unexpected(walk.error());
    std::map<core::Id, std::set<std::string>> found;
    for (const core::Id blur : walk->blurs) found[blur].insert("UzPainter's own filter 'blur'");
    evaluator::BitmapTextures textures;
    for (const ResourceWalk::Use& use : walk->uses) {
        if (use.source.kind == DagSource::Kind::Raster) {
            found[use.node].insert(use.source.raster->Describe());
            continue;
        }
        if (use.source.unsignedHeight) found[use.node].insert("a Raw or Data bitmap on Height, read as [0, 1]");
        const std::optional<evaluator::TileGrid> grid = GridOf(project, use.node);
        const std::shared_ptr<const evaluator::DecodedImage> image =
            inputs.resources ? inputs.resources->Fetch(use.source.sha256) : nullptr;
        if (!grid || !image) continue;  // the evaluation has failed for it already
        if (!evaluator::PrepareBitmap(*grid, use.source, use.channels, image, textures, use.node)) {
            found[use.node].insert(evaluator::UnrecordedBitmap(use.source).Describe());
        }
    }
    // The other gaps of the nodes the exported texture sets hold.
    std::map<core::Id, std::string> names;
    std::set<core::Id> exported;
    core::ForEachNode(project, [&](const core::NodeVisit& visit) {
        const core::Id uid = visit.layer != nullptr ? visit.layer->uid : visit.effect->uid;
        names[uid] = visit.layer != nullptr ? visit.layer->name : visit.effect->name;
        for (const PlannedFile& file : plan.files) {
            if (file.textureSetId == visit.texture_set && file.stackId == visit.stack) exported.insert(uid);
        }
    });
    for (const evaluator::SupportGap& gap : evaluator::UncertifiedNodes(project, {}, inputs.procedurals.get())) {
        if (exported.contains(gap.node)) found[gap.node].insert(gap.feature + " (" + gap.owner + ")");
    }
    // What the files read past the recordings, named by their texture set: the combined normal of an
    // empty Height on UV islands (guards.h `IslandNormalHeightRefusal`), the mesh maps written as
    // bound (plan.h `asBound`) and the channels whose base value no entry of the template gives
    // (templates.h `ProjectBaseChannel`).
    for (const PlannedFile& file : plan.files) {
        for (const core::TextureSet& set : project.texture_sets) {
            if (set.id != file.textureSetId) continue;
            names[set.id] = set.name;
            if (!ReadsCombinedNormal(file) || !HeightHasNoLayer(project, file, templates, inputs.templateId)) continue;
            const std::optional<Coverage> coverage = CoverageOf(set, inputs);
            if (coverage && IslandNormalLifted(file, *coverage)) {
                found[set.id].insert("the combined normal of a Height without layers, flat outside the UV islands too "
                                     "(decision 433)");
            }
        }
        for (const PlannedChannel& channel : file.channels) {
            const PlannedSource& source = channel.source;
            const core::Stack* stack = core::FindStack(project, file.textureSetId, file.stackId);
            if (source.type == SourceType::documentMap && source.channel && stack != nullptr) {
                const auto it = stack->channels.find(*source.channel);
                if (it != stack->channels.end() &&
                    !templates.BaseChannel(inputs.templateId, *source.channel, it->second.format,
                                           evaluator::ColourDomainOf(project.settings.color_management))) {
                    found[file.textureSetId].insert("the base value of the channel " +
                                                    std::string(core::ToString(*source.channel)) +
                                                    ", recorded on other templates only (decision 433)");
                }
            }
            if (!source.asBound || !source.meshMap) continue;
            found[file.textureSetId].insert("the meshMap \"" + source.name + "\" written as bound, texels outside the UV "
                                            "islands included (decision 433)");
        }
    }
    json::Array out;
    for (const auto& [node, reasons] : found) {
        for (const std::string& what : reasons) {
            out.push_back(json::Object{{"name", names[node]}, {"node", static_cast<std::int64_t>(node)}, {"what", what}});
        }
    }
    return out;
}

json::Object BuildReceipt(const ReceiptInputs& in) {
    const ExportPlan& plan = in.plan;
    core::ResultRecordHeader header;
    header.revision = in.revision;
    header.evaluator_profile = in.project.versions.evaluator_profile;
    header.compat_profile = in.project.versions.compat_profile;
    header.app_version = in.identity.appVersion;
    header.resource_hashes = in.resourceHashes;
    json::Object receipt = core::HeaderToJson(header);
    if (!in.proceduralSnapshots.empty()) receipt["procedural_snapshots"] = in.proceduralSnapshots;

    const std::string planText = json::WriteCanonical(PlanJson(plan));
    std::set<std::string> used{"project", "mesh", "export-plan"};
    json::Object manifestFiles;
    manifestFiles["export-plan"] = json::Object{{"path", "plan.json"},
                                                {"role", "configuration"},
                                                {"sha256", Sha256Field(core::Sha256Hex(planText), true)},
                                                {"bytes", static_cast<std::int64_t>(planText.size())}};
    const std::string projectName =
        in.projectPath.empty() ? std::string("Untitled")
                               : std::filesystem::path(in.projectPath).filename().generic_string();
    manifestFiles["project"] = json::Object{{"path", projectName},
                                            {"role", "painter-project"},
                                            {"sha256", Sha256Field(std::nullopt, false)},
                                            {"bytes", nullptr},
                                            {"revision", std::to_string(in.revision)}};
    json::Array sources{"project"};
    if (const std::optional<std::string> mesh = MeshFileName(in.project)) {
        manifestFiles["mesh"] = json::Object{{"path", *mesh},
                                             {"role", "source"},
                                             {"sha256", Sha256Field(in.project.mesh->resource, false)},
                                             {"bytes", nullptr}};
        sources.emplace_back("mesh");
    }

    json::Array files;
    json::Array outputs;
    json::Object maps;
    json::Array openItems;
    if (!in.uncertified.empty()) {
        receipt["uncertified"] = in.uncertified;
        openItems.emplace_back(std::string(kProductionNote));
    }
    std::set<std::string> presets;
    for (size_t i = 0; i < plan.files.size(); ++i) {
        const PlannedFile& file = plan.files[i];
        const EncodedFile& encoded = in.encoded[i];
        const bool statistics = file.layout == FileLayout::Statistics;
        const std::string sha = core::Sha256Hex(encoded.bytes);
        const std::string key = ManifestKey(file.relativePath, used);
        json::Array channels = ChannelsJson(in.project, file, encoded.layout, statistics);
        json::Array gaps = ConsumerGaps(file);
        for (const json::Value& gap : gaps) {
            openItems.emplace_back(file.relativePath + ": " +
                                   std::get<std::string>(std::get<json::Object>(gap.data).at("gap").data));
        }
        const std::string colourSpace = statistics ? std::string() : ColourSpaceOf(in.project, file);
        const json::Array size{static_cast<std::int64_t>(file.width), static_cast<std::int64_t>(file.height)};
        files.push_back(json::Object{
            {"path", file.relativePath},
            {"key", key},
            {"root_path", file.rootPath},
            {"preset", file.preset},
            {"bytes", static_cast<std::int64_t>(encoded.bytes.size())},
            {"sha256", sha},
            {"format", statistics ? std::string("json") : std::string(FileFormatName(file.parameters->fileFormat))},
            {"bit_depth", statistics ? json::Value(nullptr) : json::Value(BitDepthOf(file))},
            {"colour_space", statistics ? json::Value(nullptr) : json::Value(colourSpace)},
            {"size", size},
            {"layout", std::string(FileLayoutName(encoded.layout))},
            {"channels", std::move(channels)},
            {"normal", NormalJson(encoded.normalTag)},
            {"consumer_gaps", std::move(gaps)},
        });
        manifestFiles[key] = json::Object{{"path", "files/" + file.relativePath},
                                          {"role", statistics ? "report" : "map"},
                                          {"sha256", Sha256Field(sha, true)},
                                          {"bytes", static_cast<std::int64_t>(encoded.bytes.size())}};
        outputs.emplace_back(key);
        if (!statistics) {
            maps[key] = json::Object{{"resolution", size},
                                     {"bit_depth", ManifestBitDepth(file.parameters->bitDepth)},
                                     {"color_space", colourSpace}};
        }
        presets.insert(file.preset);
        // The `.uztexture` derivative (write.h `EncodedUzTexture`, decision 316; phase3.2_uze-uzmat-preset):
        // its own file, linked to its canonical file, with its engine format and binding and what its
        // negative-Z guard found.
        if (const std::optional<EncodedUzTexture>& derivative = encoded.uztexture) {
            const UzTextureOutput& planned = *file.uztexture;
            const PlannedFile* canonical = &file;
            for (const PlannedFile& other : plan.files) {
                if (other.relativePath == planned.canonical) canonical = &other;
            }
            const std::string derivedSha = core::Sha256Hex(derivative->bytes);
            const std::string derivedKey = ManifestKey(planned.relativePath, used);
            json::Array derivedChannels = ChannelsJson(in.project, *canonical, derivative->layout, false);
            json::Array derivedGaps = ConsumerGaps(*canonical);
            const auto gap = [&](std::string_view channel, std::string_view text) {
                derivedGaps.push_back(json::Object{{"channel", std::string(channel)}, {"gap", std::string(text)}});
            };
            const bool alpha = derivative->layout == FileLayout::RGBA || derivative->layout == FileLayout::LA;
            if (derivative->routed) gap("Normal", kRoutedNormalGap);
            if (planned.binding == "albedo" && alpha) gap("Opacity", kSm5OpacityGap);
            if (planned.binding == "heightmap") gap("Height", kHeightGap);
            if (planned.binding.empty() && derivedGaps.empty()) gap(canonical->fileName, kNoSlotGap);
            for (const json::Value& item : derivedGaps) {
                openItems.emplace_back(planned.relativePath + ": " +
                                       std::get<std::string>(std::get<json::Object>(item.data).at("gap").data));
            }
            json::Value negativeZ = nullptr;
            if (planned.mips == DerivativeMips::normal) {
                json::Value first = nullptr;
                if (derivative->firstNegative) {
                    first = json::Array{static_cast<std::int64_t>((*derivative->firstNegative)[0]),
                                        static_cast<std::int64_t>((*derivative->firstNegative)[1])};
                }
                negativeZ = json::Object{{"policy", std::string(NegativeZPolicyName(derivative->policy))},
                                         {"texels", static_cast<std::int64_t>(derivative->negativeTexels)},
                                         {"first", std::move(first)},
                                         {"routed", derivative->routed}};
            }
            const std::string derivedSpace = planned.srgb ? "sRGB" : "linear";
            const json::Array derivedSize{static_cast<std::int64_t>(canonical->width),
                                          static_cast<std::int64_t>(canonical->height)};
            files.push_back(json::Object{
                {"path", planned.relativePath},
                {"key", derivedKey},
                {"root_path", file.rootPath},
                {"preset", file.preset},
                {"bytes", static_cast<std::int64_t>(derivative->bytes.size())},
                {"sha256", derivedSha},
                {"format", "uztexture"},
                {"bit_depth", "8"},
                {"colour_space", derivedSpace},
                {"size", derivedSize},
                {"layout", std::string(FileLayoutName(derivative->layout))},
                {"channels", std::move(derivedChannels)},
                {"normal", NormalJson(in.encoded[static_cast<size_t>(canonical - plan.files.data())].normalTag)},
                {"consumer_gaps", std::move(derivedGaps)},
                {"uztexture",
                 json::Object{{"source", planned.canonical},
                              {"delivery", file.relativePath},
                              {"binding", planned.binding.empty() ? json::Value(nullptr) : json::Value(planned.binding)},
                              {"format", derivative->format},
                              {"srgb", planned.srgb},
                              {"mips", static_cast<std::int64_t>(derivative->mips)},
                              {"encoder", derivative->encoder},
                              {"negative_z", std::move(negativeZ)}}},
            });
            manifestFiles[derivedKey] = json::Object{{"path", "files/" + planned.relativePath},
                                                     {"role", "map"},
                                                     {"sha256", Sha256Field(derivedSha, true)},
                                                     {"bytes", static_cast<std::int64_t>(derivative->bytes.size())}};
            outputs.emplace_back(derivedKey);
            maps[derivedKey] = json::Object{{"resolution", derivedSize}, {"bit_depth", 8}, {"color_space", derivedSpace}};
        }
        if (const std::optional<EncodedDds>& derivative = encoded.dds) {
            const DdsOutput& planned = *file.dds;
            const std::string derivedSha = core::Sha256Hex(derivative->bytes);
            const std::string derivedKey = ManifestKey(planned.relativePath, used);
            const bool srgb = BcIsSrgb(planned.format);
            const std::string derivedSpace = srgb ? "sRGB" : "linear";
            json::Array derivedGaps = ConsumerGaps(file);
            derivedGaps.push_back(json::Object{{"channel", "cook"}, {"gap", std::string(kDdsCookGap)}});
            for (const json::Value& item : derivedGaps) {
                openItems.emplace_back(planned.relativePath + ": " +
                                       std::get<std::string>(std::get<json::Object>(item.data).at("gap").data));
            }
            // The mapping describes the canonical source; BC5 stores only its R and G.
            json::Array storedChannels{"R", "G"};
            if (planned.format != BcFormat::Bc5) {
                storedChannels.emplace_back("B");
                storedChannels.emplace_back("A");
            }
            files.push_back(json::Object{
                {"path", planned.relativePath},
                {"key", derivedKey},
                {"root_path", file.rootPath},
                {"preset", file.preset},
                {"bytes", static_cast<std::int64_t>(derivative->bytes.size())},
                {"sha256", derivedSha},
                {"format", "dds"},
                {"bit_depth", "8"},
                {"colour_space", derivedSpace},
                {"size", size},
                {"layout", std::string(FileLayoutName(derivative->layout))},
                {"channels", ChannelsJson(in.project, file, derivative->layout, false)},
                {"normal", NormalJson(encoded.normalTag)},
                {"consumer_gaps", std::move(derivedGaps)},
                {"dds", json::Object{{"source", planned.canonical},
                                      {"format", derivative->format},
                                      {"srgb", srgb},
                                      {"mips", static_cast<std::int64_t>(derivative->mips)},
                                      {"encoder", derivative->encoder},
                                      {"settings", derivative->settings},
                                      {"stored_channels", std::move(storedChannels)},
                                      {"lossy", true}}},
            });
            manifestFiles[derivedKey] = json::Object{{"path", "files/" + planned.relativePath},
                                                     {"role", "map"},
                                                     {"sha256", Sha256Field(derivedSha, true)},
                                                     {"bytes", static_cast<std::int64_t>(derivative->bytes.size())}};
            outputs.emplace_back(derivedKey);
            maps[derivedKey] = json::Object{{"resolution", size}, {"bit_depth", 8}, {"color_space", derivedSpace}};
        }
        // The `.uzmat` written after this file (write.h `EncodedUzMaterial`): its textures, blend,
        // the inline scene-material block and the writer's consumer gaps.
        if (const std::optional<EncodedUzMaterial>& material = encoded.material) {
            const UzMaterialOutput& planned = plan.materials[material->index];
            // Its synthesized black emissive derivative, written right before it (decision 420): no
            // canonical file, no delivered file and no channel are its source.
            if (const std::optional<EncodedUzTexture>& black = material->emissive) {
                const SynthesizedUzTexture& synthesized = *planned.synthesizedEmissive;
                const UzTextureOutput& output = synthesized.output;
                const std::string blackSha = core::Sha256Hex(black->bytes);
                const std::string blackKey = ManifestKey(output.relativePath, used);
                const std::string blackSpace = output.srgb ? "sRGB" : "linear";
                const json::Array blackSize{static_cast<std::int64_t>(synthesized.width),
                                            static_cast<std::int64_t>(synthesized.height)};
                openItems.emplace_back(output.relativePath + ": synthesized " + std::string(kSynthesizedEmissive));
                files.push_back(json::Object{
                    {"path", output.relativePath},
                    {"key", blackKey},
                    {"root_path", planned.rootPath},
                    {"preset", planned.preset},
                    {"bytes", static_cast<std::int64_t>(black->bytes.size())},
                    {"sha256", blackSha},
                    {"format", "uztexture"},
                    {"bit_depth", "8"},
                    {"colour_space", blackSpace},
                    {"size", blackSize},
                    {"layout", std::string(FileLayoutName(black->layout))},
                    {"channels", json::Array{}},
                    {"normal", nullptr},
                    {"consumer_gaps", json::Array{}},
                    {"uztexture",
                     json::Object{{"source", nullptr},
                                  {"delivery", nullptr},
                                  {"binding", output.binding.empty() ? json::Value(nullptr) : json::Value(output.binding)},
                                  {"format", black->format},
                                  {"srgb", output.srgb},
                                  {"mips", static_cast<std::int64_t>(black->mips)},
                                  {"encoder", black->encoder},
                                  {"negative_z", nullptr},
                                  {"synthesized", std::string(kSynthesizedEmissive)}}},
                });
                manifestFiles[blackKey] = json::Object{{"path", "files/" + output.relativePath},
                                                       {"role", "map"},
                                                       {"sha256", Sha256Field(blackSha, true)},
                                                       {"bytes", static_cast<std::int64_t>(black->bytes.size())}};
                outputs.emplace_back(blackKey);
                maps[blackKey] = json::Object{{"resolution", blackSize}, {"bit_depth", 8}, {"color_space", blackSpace}};
            }
            const std::string materialSha = core::Sha256Hex(material->bytes);
            const std::string materialKey = ManifestKey(planned.relativePath, used);
            json::Array materialGaps;
            for (const std::array<std::string, 3>& g : material->gaps) {
                const std::string text = g[2] + " (" + g[1] + ")";
                materialGaps.push_back(json::Object{{"channel", g[0]}, {"gap", text}});
                openItems.emplace_back(planned.relativePath + ": " + text);
            }
            materialGaps.push_back(json::Object{{"channel", "blend"}, {"gap", std::string(kBlendGap)}});
            openItems.emplace_back(planned.relativePath + ": " + std::string(kBlendGap));
            json::Value inlineMaterial = nullptr;
            try {
                inlineMaterial = json::Parse(material->inlineMaterial);
            } catch (const json::ParseError&) {
                inlineMaterial = material->inlineMaterial;
            }
            files.push_back(json::Object{
                {"path", planned.relativePath},
                {"key", materialKey},
                {"root_path", planned.rootPath},
                {"preset", planned.preset},
                {"bytes", static_cast<std::int64_t>(material->bytes.size())},
                {"sha256", materialSha},
                {"format", "uzmat"},
                {"bit_depth", nullptr},
                {"colour_space", nullptr},
                {"size", nullptr},
                {"layout", nullptr},
                {"channels", json::Array{}},
                {"normal", nullptr},
                {"consumer_gaps", std::move(materialGaps)},
                {"uzmat",
                 json::Object{{"albedo", planned.albedo},
                              {"normal", planned.normal},
                              {"orm", planned.orm},
                              {"emissive", planned.emissive},
                              {"height", planned.height.empty() ? json::Value(nullptr) : json::Value(planned.height)},
                              {"blend", material->blend},
                              {"two_sided", false},
                              {"inline_material", std::move(inlineMaterial)}}},
            });
            manifestFiles[materialKey] = json::Object{{"path", "files/" + planned.relativePath},
                                                      {"role", "export"},
                                                      {"sha256", Sha256Field(materialSha, true)},
                                                      {"bytes", static_cast<std::int64_t>(material->bytes.size())}};
            outputs.emplace_back(materialKey);
        }
    }
    // The diagnostic measure export (write.h, decision 286): the generation is not conformant.
    json::Value nonConformant = nullptr;
    if (std::any_of(in.encoded.begin(), in.encoded.end(), [](const EncodedFile& e) { return e.diagnostic; })) {
        json::Array bypassed;
        for (size_t i = 0; i < plan.files.size(); ++i) {
            for (const std::string& refusal : in.encoded[i].bypassed) {
                bypassed.push_back(json::Object{{"path", plan.files[i].relativePath}, {"refusal", refusal}});
            }
        }
        json::Array undecided;
        for (size_t i = 0; i < plan.files.size(); ++i) {
            if (in.encoded[i].undecided == 0) continue;
            undecided.push_back(json::Object{{"path", plan.files[i].relativePath},
                                             {"texels", static_cast<int64_t>(in.encoded[i].undecided)},
                                             {"rule", std::string(kUndecidedNormalRule)}});
        }
        openItems.emplace_back(std::string(kNonConformantNote));
        json::Object marked{{"mode", std::string(kDiagnosticMeasureMode)},
                            {"decision", "286"},
                            {"bypassed", std::move(bypassed)}};
        if (!undecided.empty()) marked["undecided"] = std::move(undecided);
        nonConformant = std::move(marked);
    }
    // The owner's exceptions (padding.h): EXC-013 (decision 414) for the files whose padding it
    // covers, EXC-014 (decision 417) for the files whose combined virtual normal's island edge it does.
    json::Value reliedOn = nullptr;
    json::Array relied;
    json::Array islandPadded;
    json::Array islandNormals;
    for (size_t i = 0; i < plan.files.size(); ++i) {
        if (in.encoded[i].islandPadding) islandPadded.push_back(plan.files[i].relativePath);
        if (in.encoded[i].islandNormal) islandNormals.push_back(plan.files[i].relativePath);
    }
    if (!islandPadded.empty()) {
        openItems.emplace_back(std::string(kIslandPaddingNote));
        relied.push_back(json::Object{{"exception_id", std::string(kIslandPaddingException)},
                                      {"version", static_cast<int64_t>(kIslandPaddingExceptionVersion)},
                                      {"decision", std::string(kIslandPaddingDecision)},
                                      {"paths", std::move(islandPadded)}});
    }
    if (!islandNormals.empty()) {
        openItems.emplace_back(std::string(kIslandNormalNote));
        relied.push_back(json::Object{{"exception_id", std::string(kIslandNormalException)},
                                      {"version", static_cast<int64_t>(kIslandNormalExceptionVersion)},
                                      {"decision", std::string(kIslandNormalDecision)},
                                      {"paths", std::move(islandNormals)}});
    }
    if (!relied.empty()) reliedOn = std::move(relied);
    json::Array skipped;
    for (const SkippedMap& s : plan.skipped) {
        skipped.push_back(json::Object{{"root_path", s.rootPath},
                                       {"preset", s.preset},
                                       {"file_name", s.fileName},
                                       {"kind", std::string(SkipKindName(s.kind))},
                                       {"reason", s.reason}});
        openItems.emplace_back(s.rootPath + " " + s.fileName + ": not written (" + std::string(SkipKindName(s.kind)) +
                               "): " + s.reason);
    }

    json::Value preset = nullptr;
    if (presets.size() == 1) {
        preset = json::Object{{"file", "export-plan"}, {"selector", "/files/0/preset"}};
    } else if (presets.size() > 1) {
        openItems.emplace_back("the files use " + std::to_string(presets.size()) +
                               " presets: each file's preset is in the receipt's files[].preset");
    }
    // An export that writes no file has no outputs, and Assets3D's export block needs one.
    json::Value manifestExport = nullptr;
    if (!outputs.empty()) {
        manifestExport = json::Object{
            {"sources", std::move(sources)},
            {"outputs", std::move(outputs)},
            {"moment", in.moment},
            {"preset", std::move(preset)},
            {"maps", std::move(maps)},
            {"comparison",
             json::Object{
                 {"result", "pending"}, {"report", nullptr}, {"tolerance", nullptr}, {"differences", json::Array{}}}},
            {"evidence", json::Array{json::Object{{"file", "export-plan"}}}},
            {"open_items", std::move(openItems)},
        };
    }

    receipt["schema"] = std::string(kReceiptSchema);
    receipt["build"] = in.identity.build;
    receipt["backend"] = in.execution.backend;
    receipt["adapter"] = in.execution.adapter.empty() ? json::Value(nullptr) : json::Value(in.execution.adapter);
    receipt["driver"] = in.execution.driver.empty() ? json::Value(nullptr) : json::Value(in.execution.driver);
    receipt["generation"] = in.generation;
    receipt["moment"] = in.moment;
    receipt["plan"] = "plan.json";
    receipt["plan_hash"] = plan.hash;
    receipt["files"] = std::move(files);
    receipt["skipped"] = std::move(skipped);
    receipt["manifest_files"] = std::move(manifestFiles);
    receipt["manifest_export"] = std::move(manifestExport);
    if (!nonConformant.IsNull()) receipt["non_conformant"] = std::move(nonConformant);
    if (!reliedOn.IsNull()) receipt["exceptions_relied_on"] = std::move(reliedOn);
    return receipt;
}

ReceiptSummary ReadReceipt(std::string_view text) {
    const auto fail = [](const std::string& what) -> core::ManifestError {
        return core::ManifestError("receipt: " + what);
    };
    json::Value value;
    try {
        value = json::Parse(text);
    } catch (const json::ParseError& e) {
        throw fail(e.what());
    }
    if (!value.IsObject()) throw fail("expected an object");
    const json::Object& o = std::get<json::Object>(value.data);
    const auto string = [&](const json::Object& object, const std::string& key, const std::string& where) {
        const auto it = object.find(key);
        if (it == object.end() || !it->second.IsString()) throw fail(where + key + ": expected a string");
        return std::get<std::string>(it->second.data);
    };
    if (string(o, "schema", "") != kReceiptSchema) throw fail("schema: expected " + std::string(kReceiptSchema));
    ReceiptSummary summary;
    summary.generation = string(o, "generation", "");
    summary.planHash = string(o, "plan_hash", "");
    if (!core::IsSha256Hex(summary.planHash)) throw fail("plan_hash: not a lower-case SHA-256");
    const auto files = o.find("files");
    if (files == o.end() || !files->second.IsArray()) throw fail("files: expected an array");
    for (const json::Value& item : std::get<json::Array>(files->second.data)) {
        if (!item.IsObject()) throw fail("files[]: expected an object");
        const json::Object& f = std::get<json::Object>(item.data);
        ReceiptFile file;
        file.path = string(f, "path", "files[].");
        file.sha256 = string(f, "sha256", "files[].");
        const auto bytes = f.find("bytes");
        if (bytes == f.end() || !bytes->second.IsInt() || std::get<std::int64_t>(bytes->second.data) < 0) {
            throw fail("files[].bytes: expected a non-negative integer");
        }
        file.bytes = static_cast<std::uint64_t>(std::get<std::int64_t>(bytes->second.data));
        if (!IsDeliveryPath(file.path)) throw fail("files[].path: '" + file.path + "' is not a relative delivery path");
        if (!core::IsSha256Hex(file.sha256)) throw fail("files[].sha256: not a lower-case SHA-256");
        summary.files.push_back(std::move(file));
    }
    return summary;
}

}  // namespace uzp::exporter
