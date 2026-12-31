#include "evaluator/support.h"

#include <algorithm>
#include <functional>
#include <vector>

#include "evaluator/production_sources.h"
#include "evaluator/profile.h"
#include "evaluator/sources.h"
#include "uzp_core/document/nodes.h"
#include "uzp_core/transaction/transaction.h"
#include "uzp_core/types/errors.h"

namespace uzp::evaluator {

namespace {

using core::ChannelType;
using core::EffectKind;
using core::LayerKind;
using core::ProjectionMode;
using core::SourceKind;

using Gap = std::optional<SupportGap>;

Gap Make(core::Id node, std::string feature, std::string owner) {
    return SupportGap{node, std::move(feature), std::move(owner)};
}

/// What the project's profile decides: whether a production profile (profile.h) evaluates by its own
/// rules what the exact profiles refuse. OCIO projects keep the recorded uses only.
bool Production(const core::Project& project) {
    return IsProductionProfile(project.versions.evaluator_profile) && !ReferenceOcio(project);
}

/// Legacy colour management, or OCIO with the reference program's shipped config (sources.h,
/// decision 190).
bool LegacyColour(const core::Project& project) {
    const std::string& mode = project.settings.color_management.mode;
    return mode.empty() || mode == "legacy" || ReferenceOcio(project);
}

/// Under OCIO with the reference program's shipped config, a bitmap whose use Session O and R-322
/// do not record (sources.h `OcioBitmapUseOf`): sRGB and Raw on an sRGB8 channel, Data, DataSigned
/// and NormalXYZLeft on another channel, a linear space as a mask source. The image's kind and its
/// 1:1 sampling are checked at evaluation.
Gap OcioBitmapGap(const core::Project& project, const core::Stack* stack, const core::BitmapSource& bitmap,
                  std::optional<ChannelType> channel, core::Id node) {
    if (!ReferenceOcio(project)) return std::nullopt;
    if (!channel) {
        if (OcioBitmapUseOf(project, bitmap.color_space, std::nullopt)) return std::nullopt;
    } else if (stack != nullptr) {
        const auto it = stack->channels.find(*channel);
        if (it == stack->channels.end()) return std::nullopt;
        if (OcioBitmapUseOf(project, bitmap.color_space, it->second.format)) return std::nullopt;
    } else {
        return std::nullopt;
    }
    return Make(node,
                "under OCIO, a bitmap in the colour space '" + bitmap.color_space + "' " +
                    (channel ? "on the channel " + std::string(core::ToString(*channel)) : std::string("as a mask source")),
                "phase1.15_compositor-colour-fits");
}

/// The fill content of the node of `visit` (a fill layer or a fill effect), or nullptr.
const core::FillContent* FillOf(const core::NodeVisit& visit) {
    if (visit.layer != nullptr) return visit.layer->fill ? &*visit.layer->fill : nullptr;
    return visit.effect->fill ? &*visit.effect->fill : nullptr;
}

core::Id UidOf(const core::NodeVisit& visit) { return visit.layer != nullptr ? visit.layer->uid : visit.effect->uid; }

/// Under OCIO with the reference program's shipped config, a bitmap of the fill of `visit`'s node
/// whose image is not a use Session O records (sources.h `OcioBitmapRecorded`): the image's kind
/// and its 1:1 sampling on the node's texture set in `project`, read from its PNG header as the
/// evaluation checks them (evaluate.cpp `CheckOcioBitmap`). Bitmaps whose bytes `shapes` does not
/// have, and channels the stack lacks, are left to the evaluation.
Gap OcioImageGap(const core::Project& project, const core::NodeVisit& visit, const BitmapShapes& shapes) {
    const core::FillContent* fill = FillOf(visit);
    if (!shapes || fill == nullptr || !ReferenceOcio(project)) return std::nullopt;
    const core::Id node = UidOf(visit);
    const core::Stack* stack = core::FindStack(project, visit.texture_set, visit.stack);
    const auto set = std::find_if(project.texture_sets.begin(), project.texture_sets.end(),
                                  [&](const core::TextureSet& s) { return s.id == visit.texture_set; });
    if (stack == nullptr || set == project.texture_sets.end()) return std::nullopt;
    const render::Result<UvProjection> projection = UvProjectionOf(fill->projection, node);
    if (!projection) return std::nullopt;  // FillGap refuses these projections
    const auto width = static_cast<uint32_t>(set->resolution.width);
    const auto height = static_cast<uint32_t>(set->resolution.height);
    const auto check = [&](const core::Source& source, std::optional<ChannelType> channel) -> Gap {
        if (source.kind() != SourceKind::bitmap) return std::nullopt;
        if (channel && !stack->channels.contains(*channel)) return std::nullopt;
        const core::BitmapSource& bitmap = std::get<core::BitmapSource>(source.value);
        const std::optional<OcioBitmapUse> use = OcioBitmapUseOf(
            project, bitmap.color_space,
            channel ? std::optional(stack->channels.at(*channel).format) : std::nullopt);
        if (!use) return std::nullopt;  // OcioBitmapGap refuses it
        const std::optional<BitmapShape> shape = shapes(bitmap.resource.sha256);
        if (!shape || OcioBitmapRecorded(*use, *projection, width, height, *shape)) return std::nullopt;
        return Make(node,
                    "under OCIO, a " + std::to_string(shape->width) + "x" + std::to_string(shape->height) + " " +
                        (shape->encoding == render::TexelEncoding::Unorm16 ? "16" : "8") + "-bit " +
                        (shape->channels == 1 ? "grey" : "colour") + " bitmap " +
                        (channel ? "on the channel " + std::string(core::ToString(*channel))
                                 : std::string("as a mask source")) +
                        " of a " + std::to_string(width) + "x" + std::to_string(height) +
                        " texture set (Session O records " +
                        (channel ? "an 8-bit colour bitmap on an sRGB8 channel" : "a 16-bit grey mask source") +
                        " sampled 1:1 only)",
                    "phase1.15_compositor-colour-fits, decision 190");
    };
    for (const auto& [channel, source] : fill->sources) {
        if (Gap gap = check(source, channel)) return gap;
    }
    if (fill->mono_source) return check(*fill->mono_source, std::nullopt);
    return std::nullopt;
}

/// Every OCIO bitmap gap of the fill of `visit`'s node on its stack in `project`: its colour spaces
/// and channels (`OcioBitmapGap`), then its images (`OcioImageGap`).
Gap OcioGap(const core::Project& project, const core::NodeVisit& visit, const BitmapShapes& shapes) {
    const core::FillContent* fill = FillOf(visit);
    if (fill == nullptr || !ReferenceOcio(project)) return std::nullopt;
    const core::Stack* stack = core::FindStack(project, visit.texture_set, visit.stack);
    const auto bitmap = [&](const core::Source& source, std::optional<ChannelType> channel) -> Gap {
        if (source.kind() != SourceKind::bitmap) return std::nullopt;
        return OcioBitmapGap(project, stack, std::get<core::BitmapSource>(source.value), channel, UidOf(visit));
    };
    for (const auto& [channel, source] : fill->sources) {
        if (Gap gap = bitmap(source, channel)) return gap;
    }
    if (fill->mono_source) {
        if (Gap gap = bitmap(*fill->mono_source, std::nullopt)) return gap;
    }
    return OcioImageGap(project, visit, shapes);
}

/// The colour space of a bitmap source in `stack` for `channel` (sources.h): an sRGB bitmap
/// exists on sRGB8 channels and on an L8 BaseColor, Specular or Emissive (decision 208; the image's
/// kind and its 1:1 sampling are checked at evaluation). The reference program refuses the space on
/// a user channel in any other format and on a mask's mono source (decision 174); on any other
/// channel, and for tags outside sources.h, it is not recorded. A channel the stack lacks is never
/// evaluated.
Gap BitmapColourSpaceGap(const core::Project& project, const core::Stack* stack, const core::BitmapSource& bitmap,
                         std::optional<ChannelType> channel, core::Id node) {
    switch (BitmapColourSpaceIn(project, bitmap.color_space)) {
        case BitmapColourSpace::Linear: return std::nullopt;
        case BitmapColourSpace::Srgb: {
            if (!channel) return Make(node, "an sRGB bitmap as a mask source (the reference program refuses it)", "decision 174");
            if (stack == nullptr) return std::nullopt;
            const auto it = stack->channels.find(*channel);
            if (it == stack->channels.end() || it->second.format == core::ChannelFormat::sRGB8 ||
                SrgbL8MaterialChannel(*channel, it->second.format)) {
                return std::nullopt;
            }
            const std::string format(core::ToString(it->second.format));
            if (core::ToString(*channel).starts_with("User")) {
                return Make(node, "an sRGB bitmap on a " + format + " user channel (the reference program refuses it)", "decision 174");
            }
            return Make(node,
                        "an sRGB bitmap on the " + format + " channel " + std::string(core::ToString(*channel)),
                        "phase1.15_compositor-colour-fits, decision 208");
        }
        case BitmapColourSpace::Unrecorded:
            return Make(node, "the bitmap colour space '" + bitmap.color_space + "'",
                        "phase1.15_compositor-colour-fits");
    }
    return std::nullopt;
}

/// A source of a fill (layer or fill effect) in `stack`, for `channel` (nullopt: a mask's mono
/// source).
Gap SourceGap(const core::Project& project, const core::Stack* stack, const core::Source& source,
              std::optional<ChannelType> channel, core::Id node) {
    switch (source.kind()) {
        case SourceKind::uniform_color:
            if (channel == ChannelType::Normal &&
                project.settings.normal_map_format != core::NormalMapFormat::OpenGL) {
                return Make(node, "a uniform colour on the Normal channel of a DirectX project",
                            "phase1.12_compositor-height-normal");
            }
            return std::nullopt;
        case SourceKind::bitmap: {
            const auto& bitmap = std::get<core::BitmapSource>(source.value);
            if (Gap gap = BitmapColourSpaceGap(project, stack, bitmap, channel, node)) return gap;
            return OcioBitmapGap(project, stack, bitmap, channel, node);
        }
        case SourceKind::vector: return Make(node, "a vector source", "phase4.1_nodes-vector-font-sources");
        case SourceKind::font: return Make(node, "a font source", "phase4.1_nodes-vector-font-sources");
        case SourceKind::procedural: return Make(node, "a procedural source", "phase3.3_procedural-families");
        case SourceKind::reference:
            return Make(node, "an anchor reference source", "phase4.1_nodes-instances-anchors");
    }
    return std::nullopt;
}

/// UzPainter's own grunge of a production profile (production_sources.h), at its only parameters.
bool OwnGrunge(const core::Source& source) {
    if (source.kind() != SourceKind::procedural) return false;
    const core::ProceduralRef& ref = std::get<core::ProceduralSource>(source.value).ref;
    return ref.params.empty() && !ref.preset && ref.image_inputs.empty() && ref.input_sources.empty() &&
           ref.output_mapping.empty() && !ref.mask_output && !ref.resolution_override &&
           ProductionAssetId(ref.asset, kProductionGrungeFamily).has_value();
}

/// The gap of a production mask's generator or filter (`family`) that is not one of UzPainter's own
/// (production_effects.h), binds more than its parameters or holds a value out of range.
Gap OwnEffectGap(const core::Effect& effect, std::string_view family, Gap otherwise) {
    if (!effect.procedural) return otherwise;
    const core::ProceduralRef& ref = *effect.procedural;
    const OwnEffect* own = OwnEffectOf(ref.asset);
    if (own == nullptr || own->family != family || ref.preset || !ref.image_inputs.empty() || !ref.input_sources.empty() ||
        !ref.output_mapping.empty() || ref.mask_output || ref.resolution_override) {
        return otherwise;
    }
    const render::Result<std::vector<double>> read = ReadOwnParameters(*own, ref.params, effect.uid);
    return read ? Gap{} : Make(effect.uid, read.error().reason, otherwise->owner);
}

/// What a production profile's `Triplanar` projection does not evaluate: the parts of the projection
/// no measurement covers, a Normal-channel source, and any source but a uniform colour, a bitmap or
/// one of UzPainter's own grunges.
Gap TriplanarGap(const core::FillContent& fill, core::Id node) {
    const std::string owner = "phase3.4_smart-projections";
    RasterSource probe;
    if (const render::Result<void> set = SetTriplanar(probe, fill.projection, {}, node); !set) {
        return Make(node, set.error().reason, owner);
    }
    const auto sampled = [](const core::Source& source) {
        return source.kind() == SourceKind::uniform_color || source.kind() == SourceKind::bitmap || OwnGrunge(source);
    };
    for (const auto& [channel, source] : fill.sources) {
        if (!sampled(source)) return Make(node, "a Triplanar projection of this source", owner);
        if (channel == ChannelType::Normal && source.kind() != SourceKind::uniform_color) {
            return Make(node, "a Triplanar projection on the Normal channel (use the Height channel)", owner);
        }
    }
    if (fill.mono_source && !sampled(*fill.mono_source)) return Make(node, "a Triplanar projection of this source", owner);
    return std::nullopt;
}

Gap FillGap(const core::Project& project, const core::Stack* stack, const core::FillContent& fill, core::Id node, const IProceduralSourceProvider* procedurals, bool deferProcedural, bool production) {
    if (fill.source_mode == core::SourceMode::Material) {
        // A material fill is admitted only as a procedural snapshot the provider serves through its
        // material rule on each active channel (decision 413, item 2.16): Height of the output mapped
        // to Height with the mask rule of P413-C, and BaseColor, BaseMetalness, SpecularRoughness and
        // Normal by the rules of the 2026-11-11 survey. Projections, symmetry and colour management
        // are the provider's domain checks; the layout those rules are recorded in is
        // `MaterialLayoutGap`'s. The reference program writes a material's output into every active
        // channel, so an unrecorded one is refused rather than left as the layers below give it.
        if (deferProcedural && fill.material_source && fill.material_source->kind() == SourceKind::procedural) {
            return std::nullopt;
        }
        if (!procedurals || !stack || !fill.material_source ||
            fill.material_source->kind() != SourceKind::procedural) {
            return Make(node, "the Material source mode", "phase3.2_proc-material-families");
        }
        const core::TextureSet* set = nullptr;
        for (const auto& candidate : project.texture_sets)
            for (const auto& candidateStack : candidate.stacks)
                if (candidateStack.id == stack->id) set = &candidate;
        const auto height = stack->channels.find(ChannelType::Height);
        if (!set || height == stack->channels.end()) {
            return Make(node, "a material fill whose stack has no Height channel", "phase3.2_proc-material-families");
        }
        const core::ProceduralRef& ref = std::get<core::ProceduralSource>(fill.material_source->value).ref;
        // The channel rules are implemented and match the 2026-11-11 survey and a capture of
        // another reference session on every texel, but no same-session golden is admitted yet
        // (decision 431): until one is, every channel but Height stays refused.
        for (const ChannelType channel : fill.active_channels) {
            if (channel != ChannelType::Height && stack->channels.contains(channel)) {
                return Make(node,
                            "a material fill's active " + std::string(core::ToString(channel)) +
                                " channel (its rule awaits a same-session golden)",
                            "phase3.3_procedural-families item 2.16");
            }
        }
        for (const ChannelType channel : fill.active_channels) {
            const auto target = stack->channels.find(channel);
            if (target == stack->channels.end()) continue;  // a channel the stack lacks is not evaluated
            const auto admitted = procedurals->Resolve(project, *set, channel, target->second.format, fill, ref, node, false);
            if (admitted) continue;
            const std::string reason = admitted.error().reason;
            for (const std::string_view owner : {std::string_view("phase3.3_procedural-families item 2.7"),
                                                 std::string_view("phase3.3_procedural-families item 2.16")}) {
                if (reason.find(owner) != std::string::npos) return Make(node, reason, std::string(owner));
            }
            return Make(node, reason, "phase3.2_proc-material-families");
        }
        return std::nullopt;
    }
    switch (fill.projection.mode) {
        case ProjectionMode::Fill:
        case ProjectionMode::UV: break;
        case ProjectionMode::Triplanar:
            if (production) {
                if (Gap gap = TriplanarGap(fill, node)) return gap;
                break;
            }
            [[fallthrough]];
        case ProjectionMode::Planar:
        case ProjectionMode::Spherical:
        case ProjectionMode::Cylindrical:
            return Make(node, "the " + std::string(core::ToString(fill.projection.mode)) + " projection",
                        "phase3.4_smart-projections");
        case ProjectionMode::Warp:
        case ProjectionMode::UVSetToUVSet:
            return Make(node, "the " + std::string(core::ToString(fill.projection.mode)) + " projection",
                        "phase4.1_nodes-projections");
    }
    if (fill.symmetry.enabled) return Make(node, "symmetry", "phase3.4_smart-projections");
    if (fill.projection.mode == ProjectionMode::UV) {
        const core::UVProjectionParams& uv = fill.projection.uv;
        if (uv.uv_transformation.scale_mode == core::ScaleMode::CustomPhysicalSize) {
            return Make(node, "the CustomPhysicalSize UV scale mode", "phase3.4_smart-projections");
        }
        if (uv.uv_transformation.scale_mode == core::ScaleMode::MaterialPhysicalSize) {
            return Make(node, "the MaterialPhysicalSize UV scale mode", "phase3.2_proc-material-families");
        }
        if (!production && (uv.uv_wrapping_mode == core::UVWrapMode::RepeatHorizontally ||
                            uv.uv_wrapping_mode == core::UVWrapMode::RepeatVertically)) {
            return Make(node, "the " + std::string(core::ToString(uv.uv_wrapping_mode)) + " wrap mode",
                        "phase4.2_remaining-nodes");
        }
    }
    const bool hasSource = !fill.sources.empty() || fill.mono_source || fill.material_source;
    if (hasSource && !LegacyColour(project)) {
        return Make(node, "colour management mode '" + project.settings.color_management.mode + "'",
                    "phase1.15_compositor-colour-fits");
    }
    for (const auto& [channel, source] : fill.sources) {
        if (production && OwnGrunge(source)) continue;
        if (source.kind() == SourceKind::procedural && deferProcedural) continue;
        if (source.kind() == SourceKind::procedural && procedurals && stack) {
            const core::TextureSet* set = nullptr;
            for (const auto& candidate : project.texture_sets)
                for (const auto& candidateStack : candidate.stacks)
                    if (candidateStack.id == stack->id) set = &candidate;
            const auto target = stack->channels.find(channel);
            if (!set || target == stack->channels.end()) return Make(node, "procedural target channel is absent", "phase3.3_procedural-families");
            auto admitted = procedurals->Resolve(project, *set, channel, target->second.format, fill,
                                                 std::get<core::ProceduralSource>(source.value).ref, node, false);
            if (!admitted) return Make(node, admitted.error().reason, "phase3.3_procedural-families");
            continue;
        }
        if (Gap gap = SourceGap(project, stack, source, channel, node)) return gap;
    }
    if (production && fill.mono_source && OwnGrunge(*fill.mono_source)) return std::nullopt;
    if (fill.mono_source && fill.mono_source->kind() == SourceKind::procedural) {
        // A mask fill effect's procedural source: only a snapshot the provider admits in a mask
        // (snapshot_source.h `SnapshotFillRequest`, decision 431), as the 16-bit mask source. A mask
        // does not depend on the channel: the provider ignores the channel and format it is given.
        if (deferProcedural) return std::nullopt;
        const core::TextureSet* set = nullptr;
        if (stack)
            for (const auto& candidate : project.texture_sets)
                for (const auto& candidateStack : candidate.stacks)
                    if (candidateStack.id == stack->id) set = &candidate;
        if (!procedurals || !set) return Make(node, "a procedural source", "phase3.3_procedural-families");
        auto admitted = procedurals->Resolve(project, *set, ChannelType::BaseColor, core::ChannelFormat::L16, fill,
                                             std::get<core::ProceduralSource>(fill.mono_source->value).ref, node, true);
        if (!admitted) return Make(node, admitted.error().reason, "phase3.3_procedural-families item 2.15");
        return std::nullopt;
    }
    if (fill.mono_source) return SourceGap(project, stack, *fill.mono_source, std::nullopt, node);
    return std::nullopt;
}

/// A DirectX project's Normal channel is recorded as one bitmap fill in Normal mode at opacity 1
/// without mask or effects (decision 079): any other layer with a Normal source is a gap (the
/// evaluator refuses a root list of several Normal layers itself).
Gap DirectXNormalGap(const core::Project& project, const core::Layer& layer) {
    if (project.settings.normal_map_format == core::NormalMapFormat::OpenGL || layer.kind != LayerKind::fill ||
        !layer.fill || !layer.fill->sources.contains(ChannelType::Normal)) {
        return std::nullopt;
    }
    const auto blending = layer.blending.find(ChannelType::Normal);
    const bool plain = blending == layer.blending.end() ||
                       (blending->second.mode == core::BlendingMode::Normal && blending->second.opacity == 1.0);
    if (plain && !layer.mask && layer.content_effects.empty()) return std::nullopt;
    return Make(layer.uid, "a Normal-channel layer of a DirectX project other than one bitmap fill at opacity 1",
                "phase1.12_compositor-height-normal");
}

/// A paint layer is evaluated while it is empty only: no plane bound and no content effect. Its
/// content then reads as transparent and the layer changes no channel, as the reference program's
/// empty default "Layer 1" in every Tier 0 golden (decision 348). Plane content and content effects
/// over paint are not recorded yet.
Gap PaintLayerGap(const core::Layer& layer) {
    if (!layer.paint || !layer.paint->planes.empty() || layer.paint->mono_plane) {
        return Make(layer.uid, "a paint layer holding plane content", "phase4.1_nodes-paint-layers item 2.4");
    }
    if (!layer.content_effects.empty()) {
        return Make(layer.uid, "a content effect on a paint layer", "phase4.1_nodes-paint-layers item 3.4");
    }
    return std::nullopt;
}

/// Whether `layer` contributes to `channel` of its stack: visible, not an empty paint layer, not
/// disabled on the channel, and a fill only when the channel is active (a group or paint content
/// always counts).
bool Contributes(const core::Layer& layer, ChannelType channel) {
    if (!layer.visible || core::IsEmptyPaintLayer(layer)) return false;
    const auto blending = layer.blending.find(channel);
    if (blending != layer.blending.end() && blending->second.mode == core::BlendingMode::Disable) return false;
    if (layer.kind == LayerKind::fill && layer.fill) return layer.fill->active_channels.contains(channel);
    return true;
}

/// The configuration a material fill's BaseColor, BaseMetalness, SpecularRoughness and Normal are
/// recorded in (item 2.16; the 2026-11-11 material channel survey): the fill alone over the empty
/// stack, as a visible root layer that is the only layer contributing to the channel, with no mask,
/// geometry mask or content effect, at opacity 1 in the reference program's default mode (Normal,
/// and NormalMapDetail on Normal). Checked on every edit of the stack, since another layer changes
/// it.
Gap MaterialLayoutGap(const core::Stack* stack) {
    if (stack == nullptr) return std::nullopt;
    const std::string owner = "phase3.3_procedural-families item 2.16";
    const auto material = [](const core::Layer& layer) {
        return layer.kind == LayerKind::fill && layer.fill && layer.fill->source_mode == core::SourceMode::Material;
    };
    // A material fill inside a group is not recorded on these channels.
    const std::function<Gap(const std::vector<core::Layer>&)> nested = [&](const std::vector<core::Layer>& layers) -> Gap {
        for (const core::Layer& layer : layers) {
            if (material(layer)) {
                for (const ChannelType channel : layer.fill->active_channels) {
                    if (channel != ChannelType::Height) return Make(layer.uid, "a material fill inside a group", owner);
                }
            }
            if (Gap gap = nested(layer.children)) return gap;
        }
        return std::nullopt;
    };
    for (const core::Layer& layer : stack->root_layers) {
        if (Gap gap = nested(layer.children)) return gap;
    }
    for (const core::Layer& layer : stack->root_layers) {
        if (!material(layer)) continue;
        for (const ChannelType channel : layer.fill->active_channels) {
            if (channel == ChannelType::Height || !stack->channels.contains(channel)) continue;
            const std::string name(core::ToString(channel));
            for (const core::Layer& other : stack->root_layers) {
                if (other.uid != layer.uid && Contributes(other, channel)) {
                    return Make(layer.uid, "a material fill's " + name + " channel over or under another layer", owner);
                }
            }
            const auto blending = layer.blending.find(channel);
            const core::Blending effective = blending == layer.blending.end() ? core::Blending{} : blending->second;
            const core::BlendingMode recorded =
                channel == ChannelType::Normal ? core::BlendingMode::NormalMapDetail : core::BlendingMode::Normal;
            if (!layer.visible || layer.mask || !layer.content_effects.empty() ||
                !(layer.geometry_mask == core::GeometryMask{}) || effective.mode != recorded || effective.opacity != 1.0) {
                return Make(layer.uid,
                            "a material fill's " + name + " channel outside its recorded configuration (visible, no mask "
                            "or effect, " + std::string(core::ToString(recorded)) + " at opacity 1)",
                            owner);
            }
        }
    }
    return std::nullopt;
}

Gap LayerGap(const core::Project& project, const core::Stack* stack, const core::Layer& layer, const IProceduralSourceProvider* procedurals, bool deferProcedural, bool production) {
    switch (layer.kind) {
        case LayerKind::paint:
            if (Gap gap = PaintLayerGap(layer)) return gap;
            break;
        case LayerKind::instance:
            return Make(layer.uid, "an instance layer", "phase4.1_nodes-instances-anchors");
        case LayerKind::fill:
        case LayerKind::group: break;
    }
    const core::GeometryMask& geometry = layer.geometry_mask;
    if (geometry.inclusion_list || !geometry.items.empty()) {
        if (geometry.type == core::GeometryMaskType::UVTile) {
            return Make(layer.uid, "a UVTile geometry mask", "phase4.5_uv-tiles");
        }
        if (!production) return Make(layer.uid, "a Mesh geometry mask", "phase4.2_remaining-nodes");
    }
    if (Gap gap = DirectXNormalGap(project, layer)) return gap;
    if (Gap gap = MaterialLayoutGap(stack)) return gap;
    if (layer.kind == LayerKind::fill && layer.fill) return FillGap(project, stack, *layer.fill, layer.uid, procedurals, deferProcedural, production);
    return std::nullopt;
}

Gap EffectGap(const core::Project& project, const core::Stack* layers, const core::Effect& effect,
              core::NodeStack stack, const IProceduralSourceProvider* procedurals, bool deferProcedural, bool production) {
    const bool ownMask = production && stack == core::NodeStack::Mask;
    switch (effect.kind) {
        case EffectKind::generator: {
            // One of UzPainter's own masks, at its only parameters (production_sources.h).
            if (ownMask && effect.procedural && effect.procedural->params.empty() && effect.procedural->image_inputs.empty() &&
                ProductionAssetId(effect.procedural->asset, kProductionMaskFamily)) {
                return std::nullopt;
            }
            Gap gap = Make(effect.uid, "a generator effect", "phase3.2_proc-generator-families");
            return ownMask ? OwnEffectGap(effect, kProductionGeneratorFamily, std::move(gap)) : gap;
        }
        case EffectKind::filter: {
            Gap gap = Make(effect.uid, "a filter effect", "phase3.2_proc-filter-families");
            return ownMask ? OwnEffectGap(effect, kProductionFilterFamily, std::move(gap)) : gap;
        }
        case EffectKind::paint: return Make(effect.uid, "a paint effect", "phase4.1_nodes-paint-layers");
        case EffectKind::compare_mask: return Make(effect.uid, "a compare-mask effect", "phase4.1_nodes-mask-effects");
        case EffectKind::color_selection:
            if (ownMask) {
                const render::Result<ColourSelection> read = ColourSelection::Read(effect.color_selection, effect.uid);
                return read ? Gap{} : Make(effect.uid, read.error().reason, "phase4.1_nodes-mask-effects");
            }
            return Make(effect.uid, "a colour-selection effect", "phase4.1_nodes-mask-effects");
        case EffectKind::anchor: return Make(effect.uid, "an anchor effect", "phase4.1_nodes-instances-anchors");
        case EffectKind::levels:
            if (stack == core::NodeStack::Mask && !production) {
                return Make(effect.uid, "a levels effect in a mask stack", "phase4.2_remaining-nodes");
            }
            return std::nullopt;
        case EffectKind::fill:
            if (stack == core::NodeStack::Content && !production) {
                // Every recorded content-effect order holds the Blur filter (decision 069).
                return Make(effect.uid, "a fill effect in a content stack", "phase3.2_proc-filter-families");
            }
            return effect.fill ? FillGap(project, layers, *effect.fill, effect.uid, procedurals, deferProcedural, production) : std::nullopt;
    }
    return std::nullopt;
}

Gap GapOf(const core::Project& project, const core::NodeVisit& visit, const BitmapShapes& shapes,
          const IProceduralSourceProvider* procedurals, bool deferProcedural, bool production) {
    const core::Stack* stack = core::FindStack(project, visit.texture_set, visit.stack);
    Gap found;
    if (visit.layer != nullptr) {
        found = LayerGap(project, stack, *visit.layer, procedurals, deferProcedural, production);
    } else {
        const core::Layer* owner = core::FindLayer(project, visit.owner);
        if (owner != nullptr && owner->kind == LayerKind::paint && visit.owner_stack == core::NodeStack::Content) {
            found = PaintLayerGap(*owner);
        } else {
            found = EffectGap(project, stack, *visit.effect, visit.owner_stack, procedurals, deferProcedural, production);
        }
    }
    return found ? found : OcioImageGap(project, visit, shapes);
}

}  // namespace

std::string SupportGap::Describe() const {
    return "node=" + std::to_string(node) + ": " + feature + " is a release gap (" + owner + ")";
}

std::optional<SupportGap> NodeGap(const core::Project& project, core::Id uid, const BitmapShapes& shapes, const IProceduralSourceProvider* procedurals, bool deferProcedural) {
    Gap found;
    bool seen = false;
    const bool production = Production(project);
    core::ForEachNode(project, [&](const core::NodeVisit& visit) {
        if (seen || UidOf(visit) != uid) return;
        seen = true;
        found = GapOf(project, visit, shapes, procedurals, deferProcedural, production);
    });
    return found;
}

std::vector<SupportGap> UncertifiedNodes(const core::Project& project, const BitmapShapes& shapes,
                                         const IProceduralSourceProvider* procedurals) {
    std::vector<SupportGap> out;
    if (!Production(project)) return out;
    core::ForEachNode(project, [&](const core::NodeVisit& visit) {
        if (Gap gap = GapOf(project, visit, shapes, procedurals, false, false)) out.push_back(std::move(*gap));
    });
    return out;
}

std::optional<SupportGap> FirstNewGap(const core::Project& before, const core::Project& after,
                                      const BitmapShapes& shapes, const IProceduralSourceProvider* procedurals, bool deferProcedural) {
    if (!LegacyColour(after) && after.settings.color_management.mode != before.settings.color_management.mode) {
        return Make(core::kNoId, "colour management mode '" + after.settings.color_management.mode + "'",
                    "phase1.15_compositor-colour-fits");
    }
    const core::ChangeSet changes = core::Diff(before, after);
    std::vector<core::Id> touched = changes.created;
    touched.insert(touched.end(), changes.modified.begin(), changes.modified.end());
    std::sort(touched.begin(), touched.end());
    for (const core::Id uid : touched) {
        if (Gap gap = NodeGap(after, uid, shapes, procedurals, deferProcedural)) return gap;
    }
    const auto snapshots = [](const core::Project& project) -> core::json::Value {
        const auto it = project.extra.find("procedural_snapshots");
        return it == project.extra.end() ? core::json::Value{} : it->second;
    };
    // A settings/mesh/resize edit can invalidate an untouched exact-signature source.
    Gap proceduralGap;
    core::ForEachNode(after, [&](const core::NodeVisit& visit) {
        if (proceduralGap || deferProcedural || std::binary_search(touched.begin(), touched.end(), UidOf(visit))) return;
        const auto& fill = visit.layer ? visit.layer->fill : visit.effect->fill;
        if (!fill) return;
        bool uses = false;
        for (const auto& [channel, source] : fill->sources) {
            (void)channel;
            uses = uses || source.kind() == SourceKind::procedural;
        }
        // A material fill's snapshot signature names the set's resolution and settings too.
        uses = uses || (fill->material_source && fill->material_source->kind() == SourceKind::procedural);
        // Existing unsupported refs must not prevent unrelated edits. Contextual
        // validation matters only when a formerly admitted source becomes invalid.
        if (uses && (snapshots(before) != snapshots(after) || !NodeGap(before, UidOf(visit), shapes, procedurals)))
            proceduralGap = NodeGap(after, UidOf(visit), shapes, procedurals);
    });
    if (proceduralGap) return proceduralGap;
    if (!shapes || !ReferenceOcio(after)) return std::nullopt;
    // Under OCIO a set's resolution and channels decide whether its bitmaps are a recorded use: a
    // change of them refuses a use it makes unrecorded in a node it does not touch.
    const auto changed = [&before](const core::TextureSet& set) {
        for (const core::TextureSet& old : before.texture_sets) {
            if (old.id != set.id) continue;
            if (old.resolution != set.resolution || old.stacks.size() != set.stacks.size()) return true;
            for (std::size_t s = 0; s < set.stacks.size(); ++s) {
                if (old.stacks[s].channels != set.stacks[s].channels) return true;
            }
            return false;
        }
        return false;  // a created set: its nodes are created too
    };
    Gap found;
    core::ForEachNode(after, [&](const core::NodeVisit& visit) {
        if (found || std::binary_search(touched.begin(), touched.end(), UidOf(visit))) return;
        const auto set = std::find_if(after.texture_sets.begin(), after.texture_sets.end(),
                                      [&](const core::TextureSet& s) { return s.id == visit.texture_set; });
        if (set == after.texture_sets.end() || !changed(*set)) return;
        // The node is untouched, so `visit`'s fill is also its fill in `before`.
        if (Gap gap = OcioGap(after, visit, shapes); gap && !OcioGap(before, visit, shapes)) {
            gap->feature += " once its texture set changes (bind another source first, or in the same Transaction)";
            found = gap;
        }
    });
    return found;
}

void RequireSupported(const core::Project& before, const core::Project& after, const BitmapShapes& shapes, const IProceduralSourceProvider* procedurals, bool deferProcedural) {
    if (const Gap gap = FirstNewGap(before, after, shapes, procedurals, deferProcedural)) throw core::NotYetSupported(gap->Describe());
}

}  // namespace uzp::evaluator
