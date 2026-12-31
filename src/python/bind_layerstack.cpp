// `uzpainter_native.layerstack`, `uzpainter_native.source` and `uzpainter_native.levels`: node handles, insertion and
// deletion, name addressing (LAY-06), the native `sync_stack` composite (LAY-07), fill sources and
// projections, levels parameters (bindings.h).
//
// Every setter has a getter that reads the value back through a freshly resolved handle. The
// native API never resets values when the active channels change (LAY-01): `active_channels`
// replaces the set and leaves every source as it was. Channel arguments follow the reference
// program's contexts: a node of a content stack needs a channel (None raises
// `EditionContextException`), a node of a mask stack takes None (a channel raises `ValueError`).

#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <iterator>

#include "evaluator/production_sources.h"
#include "python/bindings.h"
#include "python/edits.h"
#include "procedural/filter_observation_source.h"
#include "procedural/snapshot_source.h"
#include "python/errors.h"
#include "python/palette.h"
#include "python/session.h"
#include "python/smart_preset.h"
#include "python/stack_sync.h"
#include "store/filter_observations.h"
#include "uv/files.h"
#include "uzp_core/manifest/manifest.h"
#include "uzp_core/naming/naming.h"
#include "uzp_core/types/errors.h"
#include "uzp_core/types/resource_url.h"
#include "uzp_core/types/validation.h"

namespace uzp::python {

namespace {

using core::ChannelType;
using core::Id;

// ── Source handles (`uzpainter_native.source`) ─────────────────────────────────────────────────────────

struct SourceUniformColor {
    Id node = core::kNoId;
    ChannelArg channel;
};
struct SourceBitmap {
    Id node = core::kNoId;
    ChannelArg channel;
};
/// What a Filter source handle captured of its observation when it was created (decision 362):
/// the open project it was read from (weak, so a handle never keeps a closed store alive), that
/// project's authoritative UUID, the observation entry the Filter was bound to and the Filter's
/// complete reference. Checked again by every observed getter (`ObservationOf`).
struct ObservationLease {
    std::weak_ptr<OpenProject> open;
    std::string project_uuid;
    std::string entry_key;
    core::ProceduralRef reference;
};
struct SourceSubstance {
    Id node = core::kNoId;
    ChannelArg channel;
    /// The source of a generator or filter effect (`get_source()` takes no channel there).
    bool effect = false;
    /// The reference was of the reserved observation family when the handle was created: the
    /// handle never gains a legacy reading, even after the reference changes.
    bool origin_reserved = false;
    /// Present only for a Filter bound to an observation when the handle was created; a reserved
    /// handle without it never gains access, even after a later binding.
    std::optional<ObservationLease> lease = {};
    /// A fill's material source (`FillLayerNode.get_material_source`, decision 413): no channel,
    /// read from the fill's `material_source` in `SourceMode.Material`.
    bool material = false;
};

enum class SourceResolutionMode { Auto, Document, Manual, TextureSet, UVTile };
struct SourceResolutionOverride {
    SourceResolutionMode mode;
    std::array<int, 2> value;
    int log2_offset;
};

void CheckProceduralParameters(const core::json::Object& params) {
    for (const auto& [name, value] : params) {
        // A colour parameter is the seam's tagged colour (store::IsColourParam; item 2.16).
        if (!value.IsInt() && !value.IsDouble() && !value.IsString() && !store::IsColourParam(value)) {
            ThrowNotYetSupported("procedural parameter " + name + " is outside the scalar and colour snapshot domain");
        }
    }
}

void CheckSourceResolution(const SourceResolutionOverride& resolution) {
    switch (resolution.mode) {
        case SourceResolutionMode::Auto:
        case SourceResolutionMode::Document:
        case SourceResolutionMode::Manual:
        case SourceResolutionMode::TextureSet:
        case SourceResolutionMode::UVTile: break;
        default: throw core::ValueError("unknown procedural resolution mode");
    }
    for (int size : resolution.value) {
        if (size < 128 || size > 4096 || !std::has_single_bit(static_cast<unsigned>(size))) {
            throw core::ValueError("resolution value must contain powers of two between 128 and 4096");
        }
    }
}

struct LevelsParamsMono {
    double input_min = 0.0, input_max = 1.0, gamma = 1.0, output_min = 0.0, output_max = 1.0;
    bool clamp = false;
};
struct LevelsParamsRGB {
    std::array<double, 3> input_min{0.0, 0.0, 0.0}, input_max{1.0, 1.0, 1.0}, gamma{1.0, 1.0, 1.0},
        output_min{0.0, 0.0, 0.0}, output_max{1.0, 1.0, 1.0};
    bool clamp = false;
};

struct UVTransformationParams {
    std::optional<core::ScaleMode> scale_mode;
    std::optional<std::array<double, 2>> scale;
    std::optional<double> rotation;
    std::optional<std::array<double, 2>> offset;
};
struct UVProjectionParams {
    std::optional<core::FilteringMode> filtering_mode;
    std::optional<core::UVWrapMode> uv_wrapping_mode;
    UVTransformationParams uv_transformation;
};
/// `projection_3d` is the box: {offset, rotation, scale}, each a triple or absent.
struct TriplanarProjectionParams {
    std::optional<core::FilteringMode> filtering_mode;
    std::optional<std::string> shape_crop_mode;
    std::optional<double> hardness;
    UVTransformationParams uv_transformation;
    core::json::Object projection_3d;
};

core::json::Object NodeArgs(Id uid) { return {{"node", static_cast<std::int64_t>(uid)}}; }
core::json::Object NodeArgs(Id uid, const ChannelArg& channel) {
    core::json::Object args = NodeArgs(uid);
    args["channel"] = channel ? core::json::Value(std::string(core::ToString(*channel))) : core::json::Value(nullptr);
    return args;
}

bool InMask(const NodeInfo& info) { return info.in_mask(); }

const core::FillContent& FillOf(const NodeInfo& info, Id uid) {
    const std::optional<core::FillContent>& fill = info.layer ? info.layer->fill : info.effect->fill;
    if (!fill) throw core::ValueError("node " + std::to_string(uid) + " is not a fill");
    return *fill;
}

/// The source of `channel` (or the mono source) of a fill, nullptr when it has none.
const core::Source* SourceOf(const NodeInfo& info, Id uid, const ChannelArg& channel) {
    const core::FillContent& fill = FillOf(info, uid);
    CheckChannel(InMask(info), channel, uid);
    if (!channel) return fill.mono_source ? &*fill.mono_source : nullptr;
    const auto it = fill.sources.find(*channel);
    return it == fill.sources.end() ? nullptr : &it->second;
}

py::object SourceObject(const core::Source* source, Id uid, const ChannelArg& channel) {
    if (source == nullptr) return py::none();
    switch (source->kind()) {
        case core::SourceKind::uniform_color: return py::cast(SourceUniformColor{uid, channel});
        case core::SourceKind::bitmap: return py::cast(SourceBitmap{uid, channel});
        case core::SourceKind::vector:
        case core::SourceKind::font:
            ThrowNotYetSupported("vector and font sources are release gaps (phase4.1_nodes-vector-font-sources)");
        case core::SourceKind::procedural: {
            SourceSubstance handle{uid, channel};
            handle.origin_reserved = core::IsObservationAsset(std::get<core::ProceduralSource>(source->value).ref.asset);
            return py::cast(handle);
        }
        case core::SourceKind::reference:
            ThrowNotYetSupported("anchor reference sources are release gaps (phase4.1_nodes-instances-anchors)");
    }
    return py::none();
}

/// The colour-selection effect `uid`.
const core::Effect& SelectionOf(const NodeInfo& info, Id uid) {
    if (info.effect == nullptr || info.effect->kind != core::EffectKind::color_selection) {
        throw core::ValueError("node " + std::to_string(uid) + " is not a colour-selection effect");
    }
    return *info.effect;
}

/// The generator or filter effect `uid` (handles of opened projects; neither can be inserted yet).
const core::Effect& ProceduralEffectOf(const NodeInfo& info, Id uid) {
    if (info.effect == nullptr ||
        (info.effect->kind != core::EffectKind::generator && info.effect->kind != core::EffectKind::filter)) {
        throw core::ValueError("node " + std::to_string(uid) + " is not a generator or filter effect");
    }
    return *info.effect;
}

/// Run by `ReadProcedural` for a reserved handle before its refusal, with the effect (null for a
/// channel source): a setter's argument checks and the established Filter errors come first.
using BeforeReservedRefusal = std::function<void(const core::Project&, const core::Effect*)>;

/// The stored procedural of a source handle, read through a freshly resolved node.
/// Every SourceSubstance getter and setter reads its reference here first, except the three
/// observed Filter getters (`ObservationOf`). A reference of the reserved observation family
/// (decision 362), or a handle created on one, has no legacy reading: its pin, parameters and
/// outputs would be fabricated, so every call refuses before any mutation, after
/// `before_refusal`.
core::ProceduralRef ReadProcedural(const SourceSubstance& s, const BeforeReservedRefusal& before_refusal = {}) {
    const auto project = Read();
    const NodeInfo info = Resolve(*project, s.node);
    const core::Effect* effect = nullptr;
    core::ProceduralRef ref;
    if (s.effect) {
        effect = &ProceduralEffectOf(info, s.node);
        if (!effect->procedural) throw core::ValueError("stale handle: the effect no longer has a procedural source");
        ref = *effect->procedural;
    } else if (s.material) {
        const core::FillContent& fill = FillOf(info, s.node);
        if (fill.source_mode != core::SourceMode::Material || !fill.material_source ||
            fill.material_source->kind() != core::SourceKind::procedural) {
            throw core::ValueError("stale handle: the fill no longer has this material source");
        }
        ref = std::get<core::ProceduralSource>(fill.material_source->value).ref;
    } else {
        const core::Source* src = SourceOf(info, s.node, s.channel);
        if (src == nullptr || src->kind() != core::SourceKind::procedural) {
            throw core::ValueError("stale handle: the node no longer has this procedural source");
        }
        ref = std::get<core::ProceduralSource>(src->value).ref;
    }
    if (s.origin_reserved || core::IsObservationAsset(ref.asset)) {
        if (before_refusal) before_refusal(*project, effect);
        throw ApiError("UnsupportedProcedural",
                       "a source of the reserved observation family has no legacy reading (decision 362)");
    }
    return ref;
}

/// The observation of an observed Filter handle (decision 362, phase3.1 item 2.6h): one
/// `Current()`, one read of that open project, the handle's lease checked against it (same open
/// project, same authoritative UUID, the Filter's complete reference unchanged), then the strict
/// lookup, which refuses a missing, corrupt, foreign, stale or mismatched observation. Any
/// failure raises `UnsupportedProcedural`; nothing falls back to a legacy reading.
procedural::FilterObservation ObservationOf(const SourceSubstance& s, const std::string& what) {
    const auto refused = [&](const std::string& why) {
        return ApiError("UnsupportedProcedural", what + ": " + why + " (decision 362)");
    };
    if (!s.effect || !s.lease) throw refused("the handle holds no bound Filter observation");
    const std::shared_ptr<OpenProject> open = Session::Get().Current();
    if (s.lease->open.lock() != open) throw refused("the handle was created in another open project");
    if (open->store->project_uuid() != s.lease->project_uuid) throw refused("the project is another one");
    const std::shared_ptr<const core::Project> project = Session::Get().ReadProjectOf(open);
    const NodeInfo info = Resolve(*project, s.node);
    if (info.effect == nullptr || info.effect->kind != core::EffectKind::filter || !info.effect->procedural) {
        throw refused("the node is no longer an observed Filter");
    }
    // Typed canonical equality: ProceduralRef's == compares doubles by value and loses the sign of zero.
    if (core::json::WriteCanonical(core::ProceduralRefToJson(*info.effect->procedural)) !=
        core::json::WriteCanonical(core::ProceduralRefToJson(s.lease->reference))) {
        throw refused("the Filter's reference changed");
    }
    std::expected<procedural::FilterObservation, std::string> observed =
        procedural::ObservedFilter(*open->store, *project, s.node);
    if (!observed) throw refused(observed.error());
    if (observed->entry_key != s.lease->entry_key) throw refused("the Filter is bound to another observation");
    return std::move(*observed);
}

/// The established Filter errors (`tier0/api-probes/source-substance-booleans-filter`, steps
/// 19-24), raised for a reserved Filter before its refusal, from the effect already read.
void ReservedFilterContext(const core::Project&, const core::Effect* effect) {
    if (effect != nullptr && effect->kind == core::EffectKind::filter) ThrowEditionContext("Only valid in single channel context");
}
void ReservedFilterResolution(const core::Project&, const core::Effect* effect) {
    if (effect != nullptr && effect->kind == core::EffectKind::filter) {
        throw core::ValueError("Resolution property is not available on a FilterEffectNode.");
    }
}

/// The raw typed parameters of the Filter descriptor a reserved Filter handle is bound to, read
/// from `project` (the caller's one read), or empty when the namespace is not structurally valid,
/// the handle holds no lease, or its binding or complete reference (typed) no longer match. No
/// dynamic context is consulted: a stale entry still gives its descriptor.
std::optional<core::json::Object> LeasedDescriptorParameters(const SourceSubstance& s, const core::Project& project,
                                                             const core::Effect* effect) {
    if (!s.lease || effect == nullptr || effect->kind != core::EffectKind::filter || !effect->procedural) {
        return std::nullopt;
    }
    if (core::json::WriteCanonical(core::ProceduralRefToJson(*effect->procedural)) !=
        core::json::WriteCanonical(core::ProceduralRefToJson(s.lease->reference))) {
        return std::nullopt;
    }
    // The handle's own open project and its authoritative UUID, then a present, structurally valid
    // namespace: an absent namespace (structurally no problem) gives no descriptor, never a lookup.
    const std::shared_ptr<OpenProject> open = s.lease->open.lock();
    if (!open || open != Session::Get().Current() || open->store->project_uuid() != s.lease->project_uuid) {
        return std::nullopt;
    }
    const auto found = project.extra.find(store::kFilterObservationsKey);
    if (found == project.extra.end()) return std::nullopt;
    if (!store::ProjectFilterObservationsProblem(project, s.lease->project_uuid).empty()) return std::nullopt;
    const auto& space = std::get<core::json::Object>(found->second.data);
    const auto member = [&](const core::json::Object& object, const std::string& key) -> const core::json::Value& {
        return object.at(key);
    };
    const auto& bindings = std::get<core::json::Object>(member(space, "bindings").data);
    const auto bound = bindings.find(std::to_string(s.node));
    if (bound == bindings.end() || std::get<std::string>(bound->second.data) != s.lease->entry_key) return std::nullopt;
    const auto& entry = std::get<core::json::Object>(
        std::get<core::json::Object>(member(space, "entries").data).at(s.lease->entry_key).data);
    const auto& descriptor = std::get<core::json::Object>(
        std::get<core::json::Object>(member(space, "descriptors").data)
            .at(std::get<std::string>(entry.at("filter_descriptor").data))
            .data);
    return std::get<core::json::Object>(descriptor.at("parameters").data);
}

/// The per-parameter types of a reserved Filter's `set_parameters`, from its bound descriptor's raw
/// typed parameters (never inferred from the core reference: a raw 2.0 may be stored as 2): an
/// unknown name, a bool for an int parameter (the reference program's established TypeError) and
/// any other type mismatch raise; without a usable descriptor only the universal checks apply.
void CheckLeasedParameterTypes(const SourceSubstance& s, const core::Project& project, const core::Effect* effect,
                               const py::dict& values) {
    const std::optional<core::json::Object> parameters = LeasedDescriptorParameters(s, project, effect);
    if (!parameters) return;
    for (const auto& item : values) {
        const std::string name = item.first.cast<std::string>();
        const auto raw = parameters->find(name);
        if (raw == parameters->end()) throw core::ValueError("unknown procedural parameter: " + name);
        const auto value = item.second;
        if (py::isinstance<py::bool_>(value)) {
            if (raw->second.IsInt()) {
                throw py::type_error("Bad value for property '" + name + "': expected value of type <int32> but got <bool>.");
            }
            throw py::type_error("boolean procedural parameters require integer values");
        }
        const bool matches = (raw->second.IsInt() && py::isinstance<py::int_>(value)) ||
                             (raw->second.IsDouble() && py::isinstance<py::float_>(value)) ||
                             (raw->second.IsString() && py::isinstance<py::str>(value));
        if (!matches) throw py::type_error("procedural parameter type mismatch: " + name);
    }
}

/// The lease of a Filter source handle created now on `project` of `open`: present only when the
/// namespace is structurally valid and binds the Filter (a stale context is no reason to withhold
/// it; the getters check the context). Without it the handle never gains access.
std::optional<ObservationLease> LeaseOf(const std::shared_ptr<OpenProject>& open, const core::Project& project,
                                        Id filter, const core::ProceduralRef& reference) {
    if (!store::ProjectFilterObservationsProblem(project, open->store->project_uuid()).empty()) return std::nullopt;
    const auto space = project.extra.find(store::kFilterObservationsKey);
    if (space == project.extra.end()) return std::nullopt;
    const auto& bindings = std::get<core::json::Object>(std::get<core::json::Object>(space->second.data).at("bindings").data);
    const auto bound = bindings.find(std::to_string(filter));
    if (bound == bindings.end()) return std::nullopt;
    return ObservationLease{open, open->store->project_uuid(), std::get<std::string>(bound->second.data), reference};
}

/// The parameters of an own effect (evaluator/production_effects.h) as a script reads them: every one, its
/// stored value or its default, a switch as an int and any other as a float.
core::json::Object OwnParameters(const evaluator::OwnEffect& own, const core::ProceduralRef& ref, Id node) {
    const auto values = evaluator::ReadOwnParameters(own, ref.params, node);
    if (!values) throw core::ValueError(values.error().reason);
    core::json::Object out;
    for (std::size_t i = 0; i < values->size(); ++i) {
        const evaluator::OwnParameter& parameter = own.parameters[i];
        const double value = (*values)[i];
        out[std::string(parameter.name)] =
            parameter.integer ? core::json::Value(static_cast<std::int64_t>(value)) : core::json::Value(value);
    }
    return out;
}

/// `values` as the stored parameters of an own effect: a switch takes an int and any other parameter an int
/// or a float, inside its range.
core::json::Object OwnParameterUpdates(const evaluator::OwnEffect& own, const py::dict& values) {
    core::json::Object updates;
    for (const auto& item : values) {
        if (!py::isinstance<py::str>(item.first)) throw py::type_error("parameter names must be strings");
        const std::string name = item.first.cast<std::string>();
        const auto known = std::find_if(own.parameters.begin(), own.parameters.end(),
                                        [&](const evaluator::OwnParameter& p) { return p.name == name; });
        if (known == own.parameters.end()) throw core::ValueError("unknown procedural parameter: " + name);
        const auto value = item.second;
        const bool whole = py::isinstance<py::int_>(value) && !py::isinstance<py::bool_>(value);
        if (!whole && (known->integer || !py::isinstance<py::float_>(value))) {
            throw py::type_error("Bad value for property '" + name + "': expected value of type <" +
                                 (known->integer ? "int32" : "float") + "> but got <" +
                                 py::str(py::type::of(value).attr("__name__")).cast<std::string>() + ">.");
        }
        const double number = value.cast<double>();
        if (!(number >= 0.0 && number <= known->most)) {
            throw core::ValueError(name + " is " + (known->integer ? std::string("0 or 1") : "in [0, " +
                                   std::to_string(static_cast<int>(known->most)) + "]"));
        }
        updates[name] = known->integer ? core::json::Value(static_cast<std::int64_t>(number)) : core::json::Value(number);
    }
    return updates;
}

core::ProceduralRef& EditProcedural(core::Edit& edit, const SourceSubstance& s) {
    if (s.material) {
        core::FillContent& fill = EditFill(edit, s.node);
        if (fill.source_mode != core::SourceMode::Material || !fill.material_source ||
            fill.material_source->kind() != core::SourceKind::procedural) {
            throw core::ValueError("stale handle: the fill no longer has this material source");
        }
        return std::get<core::ProceduralSource>(fill.material_source->value).ref;
    }
    if (!s.effect) {
        return std::get<core::ProceduralSource>(EditSource(edit, s.node, s.channel, core::SourceKind::procedural).value).ref;
    }
    core::Effect& effect = EditEffect(edit, s.node);
    if (effect.kind != core::EffectKind::generator && effect.kind != core::EffectKind::filter) {
        throw core::ValueError("node " + std::to_string(s.node) + " is not a generator or filter effect");
    }
    if (!effect.procedural) throw core::ValueError("stale handle: the effect no longer has a procedural source");
    return *effect.procedural;
}

/// True for the source of a filter effect.
bool FilterSource(const SourceSubstance& s) {
    return s.effect && ProceduralEffectOf(Resolve(*Read(), s.node), s.node).kind == core::EffectKind::filter;
}

/// The reference program raises this ValueError from both the getter and the setter of a filter
/// source's resolution (python-doc; `tier0/api-probes/source-substance-booleans-filter`, r1 and
/// r2).
void CheckResolutionAvailable(const SourceSubstance& s) {
    if (FilterSource(s)) throw core::ValueError("Resolution property is not available on a FilterEffectNode.");
}

/// The texture set of a source handle and the channel its snapshot provider is asked for, with
/// that channel's format: the source's own channel, or Height for a material source (the reference
/// program's material fill activates Height only, decision 413).
struct SourceTarget {
    const core::TextureSet* set = nullptr;
    core::ChannelType channel = core::ChannelType::Height;
    core::ChannelFormat format = core::ChannelFormat::L32F;
};

SourceTarget TargetOf(const SourceSubstance& s, const core::Project& project, const NodeInfo& info,
                      const std::string& what) {
    SourceTarget target;
    for (const core::TextureSet& candidate : project.texture_sets) {
        if (candidate.id == info.texture_set) target.set = &candidate;
    }
    const core::Stack* stack = core::FindStack(project, info.texture_set, info.stack);
    const ChannelArg wanted = s.material ? ChannelArg(core::ChannelType::Height) : s.channel;
    const auto channel = stack && wanted ? stack->channels.find(*wanted) : decltype(stack->channels)::const_iterator{};
    if (target.set == nullptr || stack == nullptr || !wanted || channel == stack->channels.end()) {
        throw ApiError("UnsupportedProcedural", what + (s.material ? ": the material fill's stack has no Height channel"
                                                                  : ": the source is not a channel source of a stack"));
    }
    target.channel = *wanted;
    target.format = channel->second.format;
    return target;
}

/// The `source_metadata` recorded with the snapshot that serves this fill source's current exact
/// signature (store/snapshots.h); never inferred from the output mapping or another snapshot. A
/// material source's is the snapshot of its Height output's L32F view (`SnapshotMaterialRequest`).
store::SourceMetadata RecordedMetadata(const SourceSubstance& s, const std::string& what) {
    const core::ProceduralRef ref = ReadProcedural(s);  // a stale handle keeps its error
    if (s.effect) {
        throw ApiError("UnsupportedProcedural", what + ": a generator or filter effect source has no recorded metadata");
    }
    const std::shared_ptr<OpenProject> open = Session::Get().Current();
    const auto project = Read();
    const NodeInfo info = Resolve(*project, s.node);
    const SourceTarget target = TargetOf(s, *project, info, what);
    const procedural::SnapshotSourceProvider provider(*open->store, *project);
    auto metadata = provider.Metadata(*project, *target.set, target.channel, target.format, FillOf(info, s.node), ref,
                                      s.node, info.in_mask());
    if (!metadata) throw ApiError("UnsupportedProcedural", what + ": " + metadata.error());
    return std::move(*metadata);
}

/// The observations recorded with the snapshot serving this fill channel source's current exact
/// signature (decision 361), or none when legitimately absent (`Observations`); any other failure
/// raises `UnsupportedProcedural`, never an absence.
std::optional<store::SourceMetadata> RecordedObservations(const SourceSubstance& s, const std::string& what) {
    const core::ProceduralRef ref = ReadProcedural(s);  // a stale handle keeps its error
    const std::shared_ptr<OpenProject> open = Session::Get().Current();
    const auto project = Read();
    const NodeInfo info = Resolve(*project, s.node);
    const SourceTarget target = TargetOf(s, *project, info, what);
    const procedural::SnapshotSourceProvider provider(*open->store, *project);
    auto observed = provider.Observations(*project, *target.set, target.channel, target.format, FillOf(info, s.node),
                                          ref, s.node, info.in_mask());
    if (!observed) throw ApiError("UnsupportedProcedural", what + ": " + observed.error());
    return std::move(*observed);
}

/// The reference program's refusal of the multiple output members on a single channel source
/// (decision 412, P413-B/E): every split source, whatever its channels, raises it.
constexpr const char* kMultiContext = "Only valid in multi channel context";

/// Where an unrecorded multi-output edit is owned.
constexpr const char* kPresetsOwner = "(phase3.2_source-substance-presets-inputs)";

bool Listed(const std::vector<std::string>& names, const std::string& name) {
    return std::find(names.begin(), names.end(), name) != names.end();
}

/// The `image_inputs` the current signature's snapshot recorded, which must list `name`.
void RequireInput(const SourceSubstance& s, const std::string& name, const std::string& what) {
    const auto inputs = RecordedMetadata(s, what).image_inputs;
    if (!inputs) throw ApiError("UnsupportedProcedural", what + ": the snapshot's recording did not observe image_inputs");
    if (!Listed(*inputs, name)) {
        ThrowNotYetSupported(what + ": image input '" + name + "' is not one the recording lists " + kPresetsOwner);
    }
}

/// The plugged source of an image input as Python: None when unplugged.
py::object InputSourceObject(const core::ProceduralRef& ref, const std::string& name) {
    const auto found = ref.input_sources.find(name);
    if (found == ref.input_sources.end()) return py::none();
    py::dict result;
    if (found->second.working_colour) {
        const auto& c = *found->second.working_colour;
        py::list rgb;
        for (const double v : c) rgb.append(v);
        result["working_colour"] = rgb;
    } else {
        result["bitmap_sha256"] = found->second.bitmap_sha256;
        result["colour_space"] = found->second.colour_space;
    }
    return result;
}

/// The recorded default state of a material resource in this project (decision 413).
struct MaterialDefault {
    std::string signature;  ///< The SHA-256 of the default snapshot of Height's output.
    std::string asset;      ///< Its pin `uzasset://<family>/<id>@<version>`.
    core::json::Object params;
    std::map<std::string, std::string> output_mapping;
    std::set<core::ChannelType> active_channels;
};

const core::json::Value* MemberOf(const core::json::Value& value, std::string_view name) {
    const auto* object = std::get_if<core::json::Object>(&value.data);
    if (object == nullptr) return nullptr;
    const auto found = object->find(name);
    return found == object->end() ? nullptr : &found->second;
}

/// Among the project's snapshots whose recording observed the ResourceID `url` (`/3`) and the
/// material context (`/4`), the ones without a preset or plugged input, of a raw F32 scalar view:
/// their parameters must be one set, and Height's output must have such a snapshot. Anything else
/// raises NotYetSupported before any change.
MaterialDefault MaterialDefaultOf(const core::Project& project, const std::string& url) {
    const auto refuse = [&](const std::string& why) {
        ThrowNotYetSupported("set_material_source " + url + ": " + why + " " + kPresetsOwner);
    };
    std::map<std::string, std::vector<const store::SnapshotEntry*>> byParams;
    const std::vector<store::SnapshotEntry> entries = store::ProjectSnapshots(project);
    for (const store::SnapshotEntry& entry : entries) {
        if (!entry.error.empty() || !entry.source_metadata) continue;
        const store::SourceMetadata& metadata = *entry.source_metadata;
        if (!metadata.observed_resource_id || metadata.observed_resource_id->url != url || !metadata.contexts) continue;
        const core::json::Value* preset = MemberOf(entry.signature, "preset");
        const core::json::Value* inputs = MemberOf(entry.signature, "inputs");
        const core::json::Value* output = MemberOf(entry.signature, "output");
        const core::json::Value* channels = output ? MemberOf(*output, "channels") : nullptr;
        const core::json::Value* format = output ? MemberOf(*output, "format") : nullptr;
        const core::json::Value* params = MemberOf(entry.signature, "params");
        const auto* inputObject = inputs ? std::get_if<core::json::Object>(&inputs->data) : nullptr;
        if ((preset && !preset->IsNull()) || (inputs && (!inputObject || !inputObject->empty())) || !channels ||
            !channels->IsInt() || std::get<std::int64_t>(channels->data) != 1 || !format || !format->IsString() ||
            std::get<std::string>(format->data) != "f32" || !params) {
            continue;
        }
        byParams[core::json::WriteCanonical(*params)].push_back(&entry);
    }
    if (byParams.empty()) refuse("the project holds no recorded default state of this resource");
    if (byParams.size() != 1) refuse("the project holds " + std::to_string(byParams.size()) +
                                     " recorded states without a preset or input; no unique default");
    const std::vector<const store::SnapshotEntry*>& candidates = byParams.begin()->second;
    const core::json::Value recordedContexts(*candidates.front()->source_metadata->contexts);
    const core::json::Value* material = MemberOf(recordedContexts, "material");
    const core::json::Value* mapping = material ? MemberOf(*material, "output_mapping") : nullptr;
    const core::json::Value* active = material ? MemberOf(*material, "active_channels") : nullptr;
    const auto* mappingObject = mapping ? std::get_if<core::json::Object>(&mapping->data) : nullptr;
    const auto* activeArray = active ? std::get_if<core::json::Array>(&active->data) : nullptr;
    if (mappingObject == nullptr || activeArray == nullptr) refuse("the recording observed no material context");
    MaterialDefault result;
    for (const auto& [channel, value] : *mappingObject) {
        if (!value.IsString()) refuse("the recorded material mapping is malformed");
        result.output_mapping[channel] = std::get<std::string>(value.data);
    }
    for (const core::json::Value& item : *activeArray) {
        const auto channel = item.IsString() ? core::FromString<core::ChannelType>(std::get<std::string>(item.data))
                                             : std::nullopt;
        if (!channel) refuse("the recorded material active channels are malformed");
        result.active_channels.insert(*channel);
    }
    const auto height = result.output_mapping.find("Height");
    if (height == result.output_mapping.end()) refuse("the recorded material maps no output to Height");
    const store::SnapshotEntry* chosen = nullptr;
    for (const store::SnapshotEntry* entry : candidates) {
        const core::json::Value* id = MemberOf(*MemberOf(entry->signature, "output"), "id");
        if (id && id->IsString() && std::get<std::string>(id->data) == height->second) chosen = entry;
    }
    if (chosen == nullptr) refuse("no recorded default snapshot of the output mapped to Height");
    const core::json::Value* asset = MemberOf(chosen->signature, "asset");
    const core::json::Value* version = MemberOf(chosen->signature, "version");
    if (!asset || !asset->IsString() || !version || !version->IsString()) refuse("the snapshot's signature names no asset");
    result.signature = chosen->key;
    result.asset = std::get<std::string>(asset->data) + "@" + std::get<std::string>(version->data);
    const store::SourceMetadata& metadata = *chosen->source_metadata;
    result.params = metadata.typed_effective_parameters
                        ? *metadata.typed_effective_parameters
                        : std::get<core::json::Object>(MemberOf(chosen->signature, "params")->data);
    return result;
}

py::list Names(const std::vector<std::string>& names) {
    py::list result;
    for (const std::string& name : names) result.append(name);
    return result;
}

core::json::Object SourceArgs(const SourceSubstance& s) {
    core::json::Object args = s.effect || s.material ? NodeArgs(s.node) : NodeArgs(s.node, s.channel);
    if (s.effect) args["effect"] = true;
    if (s.material) args["material"] = true;
    return args;
}

// ── Blending ────────────────────────────────────────────────────────────────────────────────────

core::Blending ReadBlending(const NodeInfo& info, Id uid, const ChannelArg& channel) {
    if (info.effect && info.in_mask()) {
        CheckChannel(true, channel, uid);
        return info.effect->mono_blending.value_or(core::Blending{});
    }
    CheckChannel(false, channel, uid);
    const core::ChannelBlending& blending = info.layer ? info.layer->blending : info.effect->blending;
    const auto it = blending.find(*channel);
    return it == blending.end() ? core::Blending{} : it->second;
}

// ── Insertion ───────────────────────────────────────────────────────────────────────────────────

core::json::Object PositionArgs(const core::InsertPosition& p) {
    static constexpr const char* kKinds[] = {"top_of_stack", "above_node", "below_node", "inside_node"};
    return {{"kind", kKinds[static_cast<int>(p.kind)]},
            {"node", static_cast<std::int64_t>(p.node)},
            {"node_stack", std::string(core::ToString(p.node_stack))},
            {"stack", static_cast<std::int64_t>(p.stack)},
            {"texture_set", static_cast<std::int64_t>(p.texture_set)}};
}

/// Inserts a node of `type` at `position`. With a name (LAY-06), a node of that name and type
/// already in the position's list is returned instead (the call is a no-op), a node of that name
/// and another type or several such nodes fail before anything changes.
py::object Insert(const std::string& tool, const core::InsertPosition& position, core::NodeType type,
                  const std::optional<std::string>& name, Id instance_source = core::kNoId,
                  const std::function<void(core::Edit&, Id)>& configure = nullptr) {
    core::json::Object args = PositionArgs(position);
    args["type"] = std::string(core::ToString(type));
    if (name) args["name"] = *name;
    if (instance_source != core::kNoId) args["instance_source"] = static_cast<std::int64_t>(instance_source);
    Id uid = core::kNoId;
    Mutate(tool, args, [&](core::Edit& edit) { uid = InsertNode(edit, position, type, name, instance_source, configure).uid; });
    return MakeNode(*Read(), uid);
}

core::InsertPosition PositionFromStack(const StackHandle& stack) {
    return core::InsertPosition::FromStack(stack.texture_set, stack.stack);
}

// ── Node lists ──────────────────────────────────────────────────────────────────────────────────

py::list Handles(const core::Project& project, const std::vector<Id>& ids) {
    py::list list;
    for (const Id id : ids) list.append(MakeNode(project, id));
    return list;
}

template <typename T>
std::vector<Id> UidsOf(const std::vector<T>& nodes) {
    std::vector<Id> ids;
    for (const T& node : nodes) ids.push_back(node.uid);
    return ids;
}

/// The uids of the list holding `info`, top first.
std::vector<Id> Siblings(const core::Project& project, const NodeInfo& info) {
    if (info.root) return UidsOf(ResolveStack(project, {info.texture_set, info.stack}).root_layers);
    const core::Layer* owner = core::FindLayer(project, info.owner);
    switch (info.owner_stack) {
        case core::NodeStack::Substack: return UidsOf(owner->children);
        case core::NodeStack::Content: return UidsOf(owner->content_effects);
        case core::NodeStack::Mask: return UidsOf(owner->mask->effects);
    }
    return {};
}

const core::Layer& LayerOf(const NodeInfo& info, Id uid) {
    if (info.layer == nullptr) throw core::ValueError("node " + std::to_string(uid) + " is not a layer");
    return *info.layer;
}

// ── Projection parameters ───────────────────────────────────────────────────────────────────────

UVProjectionParams ParamsOf(const core::UVProjectionParams& uv) {
    return {uv.filtering_mode, uv.uv_wrapping_mode,
            {uv.uv_transformation.scale_mode, uv.uv_transformation.scale, uv.uv_transformation.rotation,
             uv.uv_transformation.offset}};
}

/// A 3D projection's parameters as `core::Projection::params` holds them; the defaults are those
/// the production profile evaluates (production_sources.h `SetTriplanar`).
TriplanarProjectionParams TriplanarOf(const core::Projection& projection) {
    TriplanarProjectionParams out;
    out.filtering_mode = projection.uv.filtering_mode;
    out.uv_transformation = ParamsOf(projection.uv).uv_transformation;
    out.hardness = evaluator::kTriplanarHardness;
    if (const auto it = projection.params.find("hardness"); it != projection.params.end()) {
        if (it->second.IsDouble()) out.hardness = std::get<double>(it->second.data);
        else if (it->second.IsInt()) out.hardness = static_cast<double>(std::get<std::int64_t>(it->second.data));
    }
    if (const auto it = projection.params.find("shape_crop_mode");
        it != projection.params.end() && it->second.IsString()) {
        out.shape_crop_mode = std::get<std::string>(it->second.data);
    }
    const core::json::Array zero{0.0, 0.0, 0.0}, one{1.0, 1.0, 1.0};
    out.projection_3d = {{"offset", zero}, {"rotation", zero}, {"scale", one}};
    if (const auto it = projection.params.find("projection_3d"); it != projection.params.end()) {
        if (const auto* box = std::get_if<core::json::Object>(&it->second.data)) {
            for (const auto& [part, triple] : *box) out.projection_3d[part] = triple;
        }
    }
    return out;
}

void SetTransformation(core::UVTransformation& to, const UVTransformationParams& from) {
    if (from.scale_mode) to.scale_mode = *from.scale_mode;
    if (from.scale) to.scale = F32(*from.scale);
    if (from.rotation) to.rotation = F32(*from.rotation);
    if (from.offset) to.offset = F32(*from.offset);
}

void TransformationArgs(core::json::Object& args, const UVTransformationParams& t) {
    if (t.scale_mode) args["scale_mode"] = std::string(core::ToString(*t.scale_mode));
    if (t.scale) args["scale"] = core::json::Array{(*t.scale)[0], (*t.scale)[1]};
    if (t.rotation) args["rotation"] = *t.rotation;
    if (t.offset) args["offset"] = core::json::Array{(*t.offset)[0], (*t.offset)[1]};
}

/// Fails with `ValueError` when the evaluator would refuse the stored parameters as malformed.
void CheckTriplanar(const core::Projection& projection, Id uid) {
    evaluator::RasterSource probe;
    const auto read = evaluator::SetTriplanar(probe, projection, std::string(), uid);
    if (!read) throw core::ValueError(read.error().Describe());
}

// ── Bindings ────────────────────────────────────────────────────────────────────────────────────

template <typename Class>
void BindFillMethods(Class& cls) {
    using Handle = typename Class::type;
    cls.def_property(
           "active_channels",
           [](const Handle& n) {
               const auto project = Read();
               const NodeInfo info = Resolve(*project, n.uid);
               const core::FillContent& fill = FillOf(info, n.uid);
               py::set channels;
               for (const ChannelType c : fill.active_channels) channels.add(py::cast(c));
               return channels;
           },
           [](const Handle& n, const std::set<ChannelType>& channels) {
               core::json::Array names;
               for (const ChannelType c : channels) names.push_back(std::string(core::ToString(c)));
               core::json::Object args = NodeArgs(n.uid);
               args["channels"] = names;
               Mutate("layerstack.FillLayerNode.active_channels", args, [&](core::Edit& edit) {
                   bool mask = false;
                   core::FillContent& fill = EditFill(edit, n.uid, &mask);
                   if (mask) throw core::ValueError("a mask-stack fill has no active channels");
                   fill.active_channels = channels;  // sources are kept as they are (LAY-01)
               });
           },
           "The channels the fill writes. Assigning it changes no source (LAY-01).")
        .def("source_mode",
             [](const Handle& n) { return FillOf(Resolve(*Read(), n.uid), n.uid).source_mode; })
        .def(
            "get_source",
            [](const Handle& n, const ChannelArg& channel) {
                const auto project = Read();
                return SourceObject(SourceOf(Resolve(*project, n.uid), n.uid, channel), n.uid, channel);
            },
            py::arg("channeltype") = py::none())
        .def(
            "set_source",
            [](const Handle& n, const ChannelArg& channel, const py::object& value,
               const std::optional<std::string>& color_space) {
                core::Source source;
                core::json::Object args = NodeArgs(n.uid, channel);
                std::optional<Color> color;
                std::optional<ResourceIdHandle> resource;
                std::optional<std::string> grunge;
                if (py::isinstance<py::str>(value)) {
                    grunge = value.cast<std::string>();
                    if (!evaluator::ProductionAssetId(*grunge, evaluator::kProductionGrungeFamily)) {
                        throw core::ValueError("no own grunge '" + *grunge + "' (resource._production_assets())");
                    }
                    core::ProceduralRef ref;
                    ref.asset = *grunge;
                    source.value = core::ProceduralSource{ref};
                    args["asset"] = *grunge;
                } else if (py::isinstance<Color>(value)) {
                    color = value.cast<Color>();
                    args["color"] = core::json::Array{color->value_raw[0], color->value_raw[1], color->value_raw[2]};
                    args["color_space"] = color->color_space.value_or("");
                } else if (py::isinstance<ResourceIdHandle>(value)) {
                    resource = value.cast<ResourceIdHandle>();
                } else if (py::hasattr(value, "identifier") && !py::isinstance<Node>(value)) {
                    resource = value.attr("identifier")().cast<ResourceIdHandle>();
                } else if (py::isinstance<AnchorPointEffectNode>(value)) {
                    ThrowNotYetSupported("anchor reference sources are release gaps (phase4.1_nodes-instances-anchors)");
                } else {
                    throw py::type_error("source must be a colormanagement.Color or a resource.ResourceID");
                }
                if (color_space && !resource) throw py::type_error("color_space is given for a bitmap source only");
                if (resource) args["resource"] = resource->name + "@" + resource->version;
                if (color_space) args["bitmap_color_space"] = *color_space;
                Mutate("layerstack.FillLayerNode.set_source", args, [&](core::Edit& edit) {
                    if (resource) {
                        const std::string sha256 = ResolveResource(edit.project(), *resource);
                        source.value = core::BitmapSource{core::ResourceBinding{sha256, std::nullopt, {}},
                                                          color_space.value_or(""), {}};
                    }
                    bool mask = false;
                    core::FillContent& fill = EditFill(edit, n.uid, &mask);
                    CheckChannel(mask, channel, n.uid);
                    if (color) {
                        source.value = StoredUniformColour(edit.project(), n.uid, channel, color->value_raw,
                                                           color->color_space);
                    }
                    if (fill.source_mode == core::SourceMode::Material) {
                        throw ApiError("RuntimeError", "the fill is in SourceMode.Material");
                    }
                    if (channel) fill.sources[*channel] = source;
                    else fill.mono_source = source;
                });
                const auto project = Read();
                return SourceObject(SourceOf(Resolve(*project, n.uid), n.uid, channel), n.uid, channel);
            },
            py::arg("channeltype"), py::arg("source"), py::arg("color_space") = py::none(),
            "Sets the channel's source. A uniform colour is stored as the reference program stores it, its working value in the "
            "Working space (decision 240). A `uzasset://production-grunge/...` URL binds one of UzPainter's own "
            "grunges, which only a production project evaluates (decision 433). A bitmap is bound in `color_space` (its tag, \"\" when None) in the same "
            "call, so the support check sees the bitmap as bound (decision 207).")
        .def(
            "reset_source",
            [](const Handle& n, const ChannelArg& channel) {
                return Mutate("layerstack.FillLayerNode.reset_source", NodeArgs(n.uid, channel), [&](core::Edit& edit) {
                    bool mask = false;
                    core::FillContent& fill = EditFill(edit, n.uid, &mask);
                    CheckChannel(mask, channel, n.uid);
                    if (channel) fill.sources.erase(*channel);
                    else fill.mono_source.reset();
                });
            },
            py::arg("channeltype") = py::none())
        .def("get_projection_mode",
             [](const Handle& n) { return FillOf(Resolve(*Read(), n.uid), n.uid).projection.mode; })
        .def("set_projection_mode",
             [](const Handle& n, core::ProjectionMode mode) {
                 core::json::Object args = NodeArgs(n.uid);
                 args["projection_mode"] = std::string(core::ToString(mode));
                 return Mutate("layerstack.FillLayerNode.set_projection_mode", args,
                               [&](core::Edit& edit) { EditFill(edit, n.uid).projection.mode = mode; });
             })
        .def("get_projection_parameters",
             [](const Handle& n) -> py::object {
                 const core::Projection& projection = FillOf(Resolve(*Read(), n.uid), n.uid).projection;
                 if (projection.mode == core::ProjectionMode::Triplanar) return py::cast(TriplanarOf(projection));
                 if (projection.mode != core::ProjectionMode::UV && projection.mode != core::ProjectionMode::Fill) {
                     ThrowNotYetSupported("parameters of the " + std::string(core::ToString(projection.mode)) +
                                          " projection are release gaps (phase3.4_smart-projections)");
                 }
                 return py::cast(ParamsOf(projection.uv));
             })
        .def("set_projection_parameters",
             [](const Handle& n, const UVProjectionParams& params) {
                 core::json::Object args = NodeArgs(n.uid);
                 const UVTransformationParams& t = params.uv_transformation;
                 if (params.filtering_mode) args["filtering_mode"] = std::string(core::ToString(*params.filtering_mode));
                 if (params.uv_wrapping_mode) args["uv_wrapping_mode"] = std::string(core::ToString(*params.uv_wrapping_mode));
                 TransformationArgs(args, t);
                 return Mutate("layerstack.FillLayerNode.set_projection_parameters", args, [&](core::Edit& edit) {
                     core::Projection& projection = EditFill(edit, n.uid).projection;
                     if (projection.mode != core::ProjectionMode::UV && projection.mode != core::ProjectionMode::Fill) {
                         throw core::ValueError("UVProjectionParams need the UV or Fill projection mode");
                     }
                     core::UVProjectionParams& uv = projection.uv;
                     if (params.filtering_mode) uv.filtering_mode = *params.filtering_mode;
                     if (params.uv_wrapping_mode) uv.uv_wrapping_mode = *params.uv_wrapping_mode;
                     SetTransformation(uv.uv_transformation, t);
                 });
             })
        .def("set_projection_parameters",
             [](const Handle& n, const TriplanarProjectionParams& params) {
                 core::json::Object args = NodeArgs(n.uid);
                 if (params.filtering_mode) args["filtering_mode"] = std::string(core::ToString(*params.filtering_mode));
                 if (params.shape_crop_mode) args["shape_crop_mode"] = *params.shape_crop_mode;
                 if (params.hardness) args["hardness"] = *params.hardness;
                 if (!params.projection_3d.empty()) args["projection_3d"] = params.projection_3d;
                 TransformationArgs(args, params.uv_transformation);
                 return Mutate("layerstack.FillLayerNode.set_projection_parameters", args, [&](core::Edit& edit) {
                     core::Projection& projection = EditFill(edit, n.uid).projection;
                     if (projection.mode != core::ProjectionMode::Triplanar) {
                         throw core::ValueError("TriplanarProjectionParams need the Triplanar projection mode");
                     }
                     if (params.filtering_mode) projection.uv.filtering_mode = *params.filtering_mode;
                     if (params.shape_crop_mode) projection.params["shape_crop_mode"] = *params.shape_crop_mode;
                     if (params.hardness) projection.params["hardness"] = F32(*params.hardness);
                     if (!params.projection_3d.empty()) projection.params["projection_3d"] = params.projection_3d;
                     SetTransformation(projection.uv.uv_transformation, params.uv_transformation);
                     CheckTriplanar(projection, n.uid);
                 });
             })
        .def("is_symmetry_enabled", [](const Handle& n) { return FillOf(Resolve(*Read(), n.uid), n.uid).symmetry.enabled; })
        .def("set_symmetry_enabled",
             [](const Handle& n, bool enabled) {
                 core::json::Object args = NodeArgs(n.uid);
                 args["enabled"] = enabled;
                 return Mutate("layerstack.FillLayerNode.set_symmetry_enabled", args,
                               [&](core::Edit& edit) { EditFill(edit, n.uid).symmetry.enabled = enabled; });
             })
        .def("get_material_source",
             [](const Handle& n) -> py::object {
                 const NodeInfo info = Resolve(*Read(), n.uid);
                 const core::FillContent& fill = FillOf(info, n.uid);
                 if (fill.source_mode != core::SourceMode::Material) {
                     throw ApiError("RuntimeError", "the fill is not in SourceMode.Material");
                 }
                 if (!fill.material_source || fill.material_source->kind() != core::SourceKind::procedural) {
                     ThrowNotYetSupported("a non-procedural material source is a release gap (phase3.2_proc-material-families)");
                 }
                 SourceSubstance handle{n.uid, std::nullopt};
                 handle.material = true;
                 return py::cast(handle);
             })
        .def("set_material_source", [](const Handle& n, const std::string& url) -> py::object {
            // Decision 413: a material is served only by the project's own multi-output capture of
            // the resource. Its default state is the one recorded state of that resource without a
            // preset or plugged input; nothing else is chosen or inferred.
            const auto project = Read();
            const NodeInfo info = Resolve(*project, n.uid);
            FillOf(info, n.uid);
            if (info.layer == nullptr || info.in_mask()) {
                ThrowNotYetSupported("set_material_source is recorded on a content-stack fill layer only " +
                                     std::string(kPresetsOwner));
            }
            const MaterialDefault found = MaterialDefaultOf(*project, url);
            core::ProceduralRef ref;
            ref.asset = found.asset;
            ref.params = found.params;
            ref.output_mapping = found.output_mapping;
            core::json::Object args = NodeArgs(n.uid);
            args["url"] = url;
            args["signature_sha256"] = found.signature;
            Mutate("layerstack.FillLayerNode.set_material_source", args, [&](core::Edit& edit) {
                core::FillContent& fill = EditFill(edit, n.uid);
                fill.source_mode = core::SourceMode::Material;
                fill.material_source = core::Source{core::ProceduralSource{ref}};
                fill.active_channels = found.active_channels;
            });
            SourceSubstance handle{n.uid, std::nullopt};
            handle.material = true;
            return py::cast(handle);
        });
}

}  // namespace

void BindLayerStack(py::module_& m, py::module_& source, py::module_& levels) {

    BindEnum<core::BlendingMode>(m, "BlendingMode");
    BindEnum<core::NodeType>(m, "NodeType");
    BindEnum<core::NodeStack>(m, "NodeStack");
    BindEnum<core::MaskBackground>(m, "MaskBackground");
    BindEnum<core::ProjectionMode>(m, "ProjectionMode");
    BindEnum<core::FilteringMode>(m, "FilteringMode");
    BindEnum<core::UVWrapMode>(m, "UVWrapMode");
    BindEnum<core::ScaleMode>(m, "ScaleMode");
    BindEnum<core::SourceMode>(source, "SourceMode");

    // ── Parameter classes ───────────────────────────────────────────────────────────────────────
    py::class_<UVTransformationParams> transformation(m, "UVTransformationParams");
    transformation
        .def(py::init([](std::optional<core::ScaleMode> scale_mode, std::optional<std::array<double, 2>> scale,
                         std::optional<double> rotation, std::optional<std::array<double, 2>> offset) {
                 return UVTransformationParams{scale_mode, scale, rotation, offset};
             }),
             py::arg("scale_mode") = py::none(), py::arg("scale") = py::none(), py::arg("rotation") = py::none(),
             py::arg("offset") = py::none())
        .def_readwrite("scale_mode", &UVTransformationParams::scale_mode)
        .def_readwrite("scale", &UVTransformationParams::scale)
        .def_readwrite("rotation", &UVTransformationParams::rotation)
        .def_readwrite("offset", &UVTransformationParams::offset);
    SealClass(transformation);
    py::class_<UVProjectionParams> projection(m, "UVProjectionParams");
    projection
        .def(py::init([](std::optional<core::FilteringMode> filtering, std::optional<core::UVWrapMode> wrapping,
                         std::optional<UVTransformationParams> transformation) {
                 return UVProjectionParams{filtering, wrapping, transformation.value_or(UVTransformationParams{})};
             }),
             py::arg("filtering_mode") = py::none(), py::arg("uv_wrapping_mode") = py::none(),
             py::arg("uv_transformation") = py::none())
        .def_readwrite("filtering_mode", &UVProjectionParams::filtering_mode)
        .def_readwrite("uv_wrapping_mode", &UVProjectionParams::uv_wrapping_mode)
        .def_readwrite("uv_transformation", &UVProjectionParams::uv_transformation);
    SealClass(projection);
    py::class_<TriplanarProjectionParams> triplanar(m, "TriplanarProjectionParams");
    triplanar
        .def(py::init([](std::optional<core::FilteringMode> filtering, std::optional<std::string> crop,
                         std::optional<double> hardness, std::optional<UVTransformationParams> transformation,
                         const py::object& projection_3d) {
                 TriplanarProjectionParams out{filtering, crop, hardness, transformation.value_or(UVTransformationParams{}), {}};
                 if (!projection_3d.is_none()) {
                     const core::json::Value box = ToJson(projection_3d);
                     if (!box.IsObject()) throw py::type_error("projection_3d is a dict of offset, rotation and scale triples");
                     out.projection_3d = std::get<core::json::Object>(box.data);
                 }
                 return out;
             }),
             py::arg("filtering_mode") = py::none(), py::arg("shape_crop_mode") = py::none(),
             py::arg("hardness") = py::none(), py::arg("uv_transformation") = py::none(),
             py::arg("projection_3d") = py::none(),
             "A Triplanar projection's parameters, which only a production project evaluates (decision 433): a field "
             "left None is not changed. `projection_3d` is {offset, rotation, scale}, one triple each.")
        .def_readwrite("filtering_mode", &TriplanarProjectionParams::filtering_mode)
        .def_readwrite("shape_crop_mode", &TriplanarProjectionParams::shape_crop_mode)
        .def_readwrite("hardness", &TriplanarProjectionParams::hardness)
        .def_readwrite("uv_transformation", &TriplanarProjectionParams::uv_transformation)
        .def_property_readonly("projection_3d", [](const TriplanarProjectionParams& p) { return FromJson(p.projection_3d); });
    SealClass(triplanar);

    py::class_<LevelsParamsMono> mono(levels, "LevelsParamsMono");
    mono.def(py::init([](double a, double b, double g, double c, double d, bool clamp) {
                 return LevelsParamsMono{a, b, g, c, d, clamp};
             }),
             py::arg("input_min") = 0.0, py::arg("input_max") = 1.0, py::arg("gamma") = 1.0, py::arg("output_min") = 0.0,
             py::arg("output_max") = 1.0, py::arg("clamp") = false)
        .def_readwrite("input_min", &LevelsParamsMono::input_min)
        .def_readwrite("input_max", &LevelsParamsMono::input_max)
        .def_readwrite("gamma", &LevelsParamsMono::gamma)
        .def_readwrite("output_min", &LevelsParamsMono::output_min)
        .def_readwrite("output_max", &LevelsParamsMono::output_max)
        .def_readwrite("clamp", &LevelsParamsMono::clamp);
    SealClass(mono);
    using Triple = std::array<double, 3>;
    py::class_<LevelsParamsRGB> rgb(levels, "LevelsParamsRGB");
    rgb.def(py::init([](Triple a, Triple b, Triple g, Triple c, Triple d, bool clamp) {
                return LevelsParamsRGB{a, b, g, c, d, clamp};
            }),
            py::arg("input_min") = Triple{0, 0, 0}, py::arg("input_max") = Triple{1, 1, 1},
            py::arg("gamma") = Triple{1, 1, 1}, py::arg("output_min") = Triple{0, 0, 0},
            py::arg("output_max") = Triple{1, 1, 1}, py::arg("clamp") = false)
        .def_readwrite("input_min", &LevelsParamsRGB::input_min)
        .def_readwrite("input_max", &LevelsParamsRGB::input_max)
        .def_readwrite("gamma", &LevelsParamsRGB::gamma)
        .def_readwrite("output_min", &LevelsParamsRGB::output_min)
        .def_readwrite("output_max", &LevelsParamsRGB::output_max)
        .def_readwrite("clamp", &LevelsParamsRGB::clamp);
    SealClass(rgb);

    // ── Sources ─────────────────────────────────────────────────────────────────────────────────
    py::enum_<SourceResolutionMode>(source, "_ResolutionMode", py::arithmetic())
        .value("Auto", SourceResolutionMode::Auto)
        .value("Document", SourceResolutionMode::Document)
        .value("Manual", SourceResolutionMode::Manual)
        .value("TextureSet", SourceResolutionMode::TextureSet)
        .value("UVTile", SourceResolutionMode::UVTile);
    py::class_<SourceUniformColor> uniform(source, "SourceUniformColor");
    uniform
        .def("get_color",
             [](const SourceUniformColor& s) {
                 const auto project = Read();
                 const core::Source* src = SourceOf(Resolve(*project, s.node), s.node, s.channel);
                 if (src == nullptr || src->kind() != core::SourceKind::uniform_color) {
                     throw core::ValueError("stale handle: the node no longer has this uniform colour source");
                 }
                 const auto& u = std::get<core::UniformColorSource>(src->value);
                 return Color{u.rgb, u.color_space.empty() ? std::nullopt : std::optional<std::string>(u.color_space)};
             })
        .def("set_color", [](const SourceUniformColor& s, const Color& color) {
            core::json::Object args = NodeArgs(s.node, s.channel);
            args["color"] = core::json::Array{color.value_raw[0], color.value_raw[1], color.value_raw[2]};
            args["color_space"] = color.color_space.value_or("");
            return Mutate("source.SourceUniformColor.set_color", args, [&](core::Edit& edit) {
                auto& u = std::get<core::UniformColorSource>(
                    EditSource(edit, s.node, s.channel, core::SourceKind::uniform_color).value);
                const core::UniformColorSource stored =
                    StoredUniformColour(edit.project(), s.node, s.channel, color.value_raw, color.color_space);
                u.rgb = stored.rgb;
                u.color_space = stored.color_space;
            });
        });
    SealClass(uniform);

    py::class_<SourceBitmap> bitmap(source, "SourceBitmap");
    const auto read_bitmap = [](const SourceBitmap& s) {
        const auto project = Read();
        const core::Source* src = SourceOf(Resolve(*project, s.node), s.node, s.channel);
        if (src == nullptr || src->kind() != core::SourceKind::bitmap) {
            throw core::ValueError("stale handle: the node no longer has this bitmap source");
        }
        return std::make_pair(project, std::get<core::BitmapSource>(src->value));
    };
    bitmap
        .def("resource_id",
             [read_bitmap](const SourceBitmap& s) {
                 const auto [project, b] = read_bitmap(s);
                 return ResourceIdOf(*project, b.resource.sha256);
             })
        .def("get_color_space", [read_bitmap](const SourceBitmap& s) { return read_bitmap(s).second.color_space; })
        .def("set_color_space",
             [](const SourceBitmap& s, const py::object& space) {
                 const std::string name = py::isinstance<py::str>(space) ? space.cast<std::string>()
                                                                         : space.attr("name").cast<std::string>();
                 core::json::Object args = NodeArgs(s.node, s.channel);
                 args["color_space"] = name;
                 return Mutate("source.SourceBitmap.set_color_space", args, [&](core::Edit& edit) {
                     std::get<core::BitmapSource>(EditSource(edit, s.node, s.channel, core::SourceKind::bitmap).value)
                         .color_space = name;
                 });
             })
        .def("reset_color_space", [](const SourceBitmap& s) {
            return Mutate("source.SourceBitmap.reset_color_space", NodeArgs(s.node, s.channel), [&](core::Edit& edit) {
                std::get<core::BitmapSource>(EditSource(edit, s.node, s.channel, core::SourceKind::bitmap).value).color_space = "";
            });
        });
    SealClass(bitmap);

    py::class_<SourceResolutionOverride> resolution(source, "_ResolutionOverride");
    resolution.def(py::init([](SourceResolutionMode mode, std::array<int, 2> value, int offset) {
                      SourceResolutionOverride result{mode, value, offset};
                      CheckSourceResolution(result);
                      return result;
                  }), py::arg("mode"), py::arg("value"), py::arg("log2_offset"))
        .def_readonly("mode", &SourceResolutionOverride::mode)
        .def_readonly("value", &SourceResolutionOverride::value)
        .def_readonly("log2_offset", &SourceResolutionOverride::log2_offset);
    SealClass(resolution);

    const auto read_procedural = [](const SourceSubstance& s) { return ReadProcedural(s); };
    const auto output_key = [](const SourceSubstance& s, const core::ProceduralRef& ref) {
        // Observed on a filter source (`source-substance-booleans-filter`); a generator source's
        // behaviour is unrecorded and stays refused below.
        if (FilterSource(s) || s.material) ThrowEditionContext("Only valid in single channel context");
        if (!s.channel || ref.output_mapping.size() != 1) {
            ThrowNotYetSupported("active_output requires an explicit single-channel procedural source");
        }
        const std::string key(core::ToString(*s.channel));
        const auto output = ref.output_mapping.find(key);
        if (output == ref.output_mapping.end() || output->second.empty()) {
            throw core::ValueError("procedural source has no explicit active output for this channel");
        }
        return key;
    };
    py::class_<SourceSubstance> substance(source, "SourceSubstance");
    substance
        .def("get_parameters", [read_procedural](const SourceSubstance& s) {
            if (s.origin_reserved && s.effect) {
                const procedural::FilterObservation observed = ObservationOf(s, "get_parameters");
                if (!observed.parameters) {
                    throw ApiError("UnsupportedProcedural", "get_parameters: the recording did not observe them");
                }
                return FromJson(*observed.parameters);
            }
            const auto ref = read_procedural(s);
            if (const evaluator::OwnEffect* own = evaluator::OwnEffectOf(ref.asset)) {
                return FromJson(OwnParameters(*own, ref, s.node));
            }
            CheckProceduralParameters(ref.params);
            return FromJson(ref.params);
        })
        .def("set_parameters", [](const SourceSubstance& s, const py::dict& values) {
            // A reserved source: the documented argument types are checked, then the call refuses.
            const auto ref = ReadProcedural(s, [&](const core::Project& project, const core::Effect* effect) {
                for (const auto& item : values) {
                    if (!py::isinstance<py::str>(item.first)) throw py::type_error("parameter names must be strings");
                    const auto value = item.second;
                    if (!py::isinstance<py::bool_>(value) && !py::isinstance<py::int_>(value) &&
                        !py::isinstance<py::float_>(value) && !py::isinstance<py::str>(value)) {
                        throw py::type_error("procedural parameter type mismatch: " + item.first.cast<std::string>());
                    }
                    if (py::isinstance<py::float_>(value) && !std::isfinite(value.cast<double>())) {
                        throw core::ValueError("procedural parameters must be finite");
                    }
                }
                CheckLeasedParameterTypes(s, project, effect, values);
            });
            CheckProceduralParameters(ref.params);
            if (s.material) {
                ThrowNotYetSupported("set_parameters on a material source is unrecorded " + std::string(kPresetsOwner));
            }
            core::json::Object updates;
            const evaluator::OwnEffect* own = evaluator::OwnEffectOf(ref.asset);
            if (own != nullptr) updates = OwnParameterUpdates(*own, values);
            for (const auto& item : own != nullptr ? py::dict() : values) {
                if (!py::isinstance<py::str>(item.first)) throw py::type_error("parameter names must be strings");
                const std::string name = item.first.cast<std::string>();
                const auto existing = ref.params.find(name);
                if (existing == ref.params.end()) throw core::ValueError("unknown procedural parameter: " + name);
                const auto value = item.second;
                if (store::IsColourParam(existing->second)) {
                    // The reference program's `set_parameters` takes only a Color for a colour
                    // parameter; the facade passes one as its tagged value. No recording observed a
                    // colour edit's readback on a snapshot source, so it selects no snapshot (item
                    // 2.16).
                    if (!py::isinstance<py::dict>(value)) {
                        throw py::type_error("Bad value for property '" + name + "': expected value of type <Color>");
                    }
                    ThrowNotYetSupported("editing the colour parameter " + name +
                                         " of a snapshot source is unrecorded (phase3.3_procedural-families item 2.16)");
                }
                if (py::isinstance<py::bool_>(value)) {
                    // The reference program's refusal of a bool for an integer parameter, value
                    // unchanged (`tier0/api-probes/source-substance-booleans-filter`); other types
                    // are unrecorded.
                    if (existing->second.IsInt()) {
                        throw py::type_error("Bad value for property '" + name +
                                             "': expected value of type <int32> but got <bool>.");
                    }
                    throw py::type_error("boolean procedural parameters require integer values");
                }
                if (existing->second.IsInt() && py::isinstance<py::int_>(value)) {
                    updates[name] = value.cast<std::int64_t>();
                } else if (existing->second.IsDouble() && py::isinstance<py::float_>(value)) {
                    const double number = value.cast<double>();
                    if (!std::isfinite(number)) throw core::ValueError("procedural parameters must be finite");
                    updates[name] = number;
                } else if (existing->second.IsString() && py::isinstance<py::str>(value)) {
                    updates[name] = value.cast<std::string>();
                } else {
                    throw py::type_error("procedural parameter type mismatch: " + name);
                }
            }
            auto args = SourceArgs(s);
            args["parameters"] = updates;
            return Mutate("source.SourceSubstance.set_parameters", args, [&](core::Edit& edit) {
                auto& target = EditProcedural(edit, s);
                for (const auto& [name, value] : updates) target.params[name] = value;
            });
        })
        .def("resource_id", [read_procedural](const SourceSubstance& s) -> py::object {
            if (s.origin_reserved && s.effect) {
                const procedural::FilterObservation observed = ObservationOf(s, "resource_id");
                if (!observed.resource_id) {
                    throw ApiError("UnsupportedProcedural", "resource_id: the recording did not observe it");
                }
                const auto part = [&](const char* name) {
                    return std::get<std::string>(observed.resource_id->at(name).data);
                };
                return py::cast(ObservedResourceIdHandle{part("context"), part("name"), part("version"), part("url")});
            }
            const auto asset = core::ParseAssetUrl(read_procedural(s).asset);
            const ResourceIdHandle pin{"uzasset", asset.family + "/" + asset.id, asset.version};
            // Effect and mono mask sources hold no recorded observations: their pin, as before.
            if (s.effect || (!s.channel && !s.material)) return py::cast(pin);
            // Decision 361: the ResourceID the recording of this exact signature observed, when it
            // did; the internal pin when legitimately absent. Errors propagate.
            const auto observed = RecordedObservations(s, "resource_id");
            if (!observed || !observed->observed_resource_id) return py::cast(pin);
            const store::ObservedResourceId& id = *observed->observed_resource_id;
            return py::cast(ObservedResourceIdHandle{id.context, id.name, id.version, id.url});
        })
        // The outputs the recording observed for the snapshot of this source's current exact
        // signature (store/snapshots.h `source_metadata`); never inferred from the output mapping.
        .def_property_readonly("image_outputs", [](const SourceSubstance& s) {
            if (s.origin_reserved && s.effect) {
                const procedural::FilterObservation observed = ObservationOf(s, "image_outputs");
                if (!observed.image_outputs) {
                    throw ApiError("UnsupportedProcedural", "image_outputs: the recording did not observe them");
                }
                return Names(*observed.image_outputs);
            }
            return Names(RecordedMetadata(s, "image_outputs").image_outputs);
        })
        // Private: the facade keeps an observation-origin handle (its lease) instead of re-resolving it.
        .def_property_readonly("_observation_origin", [](const SourceSubstance& s) { return s.origin_reserved; })
        .def_property_readonly("image_inputs", [](const SourceSubstance& s) {
            const auto inputs = RecordedMetadata(s, "image_inputs").image_inputs;
            if (!inputs) throw ApiError("UnsupportedProcedural", "image_inputs: the snapshot's recording did not observe them");
            return Names(*inputs);
        })
        .def("get_preset_list", [](const SourceSubstance& s) {
            const auto presets = RecordedMetadata(s, "get_preset_list").presets;
            if (!presets) throw ApiError("UnsupportedProcedural", "get_preset_list: the snapshot's recording did not observe it");
            return Names(*presets);
        })
        .def("get_properties", [](const SourceSubstance& s) {
            const auto properties = RecordedMetadata(s, "get_properties").properties;
            if (!properties) throw ApiError("UnsupportedProcedural", "get_properties: the snapshot's recording did not observe it");
            py::dict result;
            const std::string source = "source " + std::to_string(s.node) + "/" +
                                       (s.channel ? std::string(core::ToString(*s.channel)) : std::string("mono"));
            for (const auto& [name, description] : *properties) {
                // Every getter re-reads the descriptor for the source's current exact signature.
                result[py::str(name)] = SourcePropertyObject(source + "/" + name, [s, name = name] {
                    const auto now = RecordedMetadata(s, "Property " + name).properties;
                    const auto found = now ? now->find(name) : core::json::Object::const_iterator{};
                    if (!now || found == now->end()) {
                        throw ApiError("UnsupportedProcedural",
                                       "Property " + name + ": the current signature's recording does not observe it");
                    }
                    return std::get<core::json::Object>(found->second.data);
                });
            }
            return result;
        })
        .def_property("active_output", [output_key](const SourceSubstance& s) {
            const auto ref = ReadProcedural(s, ReservedFilterContext);
            return ref.output_mapping.at(output_key(s, ref));
        }, [output_key](const SourceSubstance& s, const std::string& output) {
            const auto key = output_key(s, ReadProcedural(s, [&](const core::Project& project, const core::Effect* effect) {
                ReservedFilterContext(project, effect);
                if (output.empty()) throw core::ValueError("active_output must not be empty");
            }));
            if (output.empty()) throw core::ValueError("active_output must not be empty");
            auto args = SourceArgs(s);
            args["output"] = output;
            Mutate("source.SourceSubstance.active_output", args, [&](core::Edit& edit) {
                auto& ref = EditProcedural(edit, s);
                ref.output_mapping.at(key) = output;
            });
        })
        .def_property("resolution", [](const SourceSubstance& s) -> py::object {
            const auto ref = ReadProcedural(s, ReservedFilterResolution);
            CheckResolutionAvailable(s);
            if (!ref.resolution_override) return py::none();
            SourceResolutionOverride result{SourceResolutionMode::Auto, {128, 128}, 0};
            if (const auto* legacy = std::get_if<core::Resolution>(&*ref.resolution_override)) {
                result.mode = SourceResolutionMode::Manual;
                result.value = {legacy->width, legacy->height};
            } else {
                const auto& stored = std::get<core::ProceduralResolutionOverride>(*ref.resolution_override);
                using Mode = core::ProceduralResolutionMode;
                switch (stored.mode) {
                    case Mode::Auto: result.mode = SourceResolutionMode::Auto; break;
                    case Mode::Asset: case Mode::Document: result.mode = SourceResolutionMode::Document; break;
                    case Mode::Custom: case Mode::Manual: result.mode = SourceResolutionMode::Manual; break;
                    case Mode::TextureSet: result.mode = SourceResolutionMode::TextureSet; break;
                    case Mode::UVTile: result.mode = SourceResolutionMode::UVTile; break;
                }
                result.value = stored.value;
                result.log2_offset = stored.log2_offset;
            }
            CheckSourceResolution(result);
            return py::cast(result);
        }, [](const SourceSubstance& s, const SourceResolutionOverride& value) {
            ReadProcedural(s, [&](const core::Project& project, const core::Effect* effect) {
                ReservedFilterResolution(project, effect);
                CheckSourceResolution(value);
            });
            CheckResolutionAvailable(s);
            CheckSourceResolution(value);
            if (s.material) {
                ThrowNotYetSupported("the resolution of a material source is unrecorded " + std::string(kPresetsOwner));
            }
            auto args = SourceArgs(s);
            args["mode"] = static_cast<int>(value.mode);
            args["value"] = core::json::Array{value.value[0], value.value[1]};
            args["log2_offset"] = value.log2_offset;
            Mutate("source.SourceSubstance.resolution", args, [&](core::Edit& edit) {
                auto& ref = EditProcedural(edit, s);
                core::ProceduralResolutionOverride stored;
                if (ref.resolution_override) {
                    if (const auto* current = std::get_if<core::ProceduralResolutionOverride>(&*ref.resolution_override)) {
                        stored = *current;
                    } else {
                        stored.extra = std::get<core::Resolution>(*ref.resolution_override).extra;
                    }
                }
                using Mode = core::ProceduralResolutionMode;
                switch (value.mode) {
                    case SourceResolutionMode::Auto: stored.mode = Mode::Auto; break;
                    case SourceResolutionMode::Document:
                        if (stored.mode != Mode::Asset) stored.mode = Mode::Document;
                        break;
                    case SourceResolutionMode::Manual:
                        if (stored.mode != Mode::Custom) stored.mode = Mode::Manual;
                        break;
                    case SourceResolutionMode::TextureSet: stored.mode = Mode::TextureSet; break;
                    case SourceResolutionMode::UVTile: stored.mode = Mode::UVTile; break;
                }
                stored.value = value.value;
                stored.log2_offset = value.log2_offset;
                ref.resolution_override = stored;
            });
        })
        // Decision 412/413: the multiple output context. The facade builds the reference program's
        // OutputMapping and mask_output over these private members.
        .def("_output_mapping", [](const SourceSubstance& s) {
            const auto ref = ReadProcedural(s);
            if (!s.material) ThrowEditionContext(kMultiContext);
            py::dict result;
            for (const auto& [channel, output] : ref.output_mapping) result[py::str(channel)] = output;
            return result;
        })
        .def("_set_output_mapping", [](const SourceSubstance& s, const std::string& channel, const std::string& output) {
            ReadProcedural(s);
            if (!s.material) ThrowEditionContext(kMultiContext);
            if (!core::FromString<core::ChannelType>(channel)) throw core::ValueError("unknown channel type: " + channel);
            const auto outputs = RecordedMetadata(s, "output_mapping").image_outputs;
            if (!Listed(outputs, output)) {
                ThrowNotYetSupported("an output_mapping value outside image_outputs is unrecorded " +
                                     std::string(kPresetsOwner));
            }
            auto args = SourceArgs(s);
            args["mapped_channel"] = channel;
            args["output"] = output;
            Mutate("source.SourceSubstance.output_mapping", args,
                   [&](core::Edit& edit) { EditProcedural(edit, s).output_mapping[channel] = output; });
        })
        .def("_mask_output", [](const SourceSubstance& s) -> py::object {
            const auto ref = ReadProcedural(s);
            if (!s.material) ThrowEditionContext(kMultiContext);
            if (!ref.mask_output) return py::none();
            return py::str(*ref.mask_output);
        })
        .def("_set_mask_output", [](const SourceSubstance& s, const std::string& output) {
            ReadProcedural(s);
            if (!s.material) ThrowEditionContext(kMultiContext);
            const auto outputs = RecordedMetadata(s, "mask_output").image_outputs;
            if (!Listed(outputs, output)) {
                ThrowNotYetSupported("a mask_output outside image_outputs is unrecorded " + std::string(kPresetsOwner));
            }
            auto args = SourceArgs(s);
            args["output"] = output;
            Mutate("source.SourceSubstance.mask_output", args,
                   [&](core::Edit& edit) { EditProcedural(edit, s).mask_output = output; });
        })
        .def("_material_context", [](const SourceSubstance& s) {
            const auto contexts = RecordedMetadata(s, "contexts").contexts;
            if (!contexts) throw ApiError("UnsupportedProcedural", "contexts: the snapshot's recording did not observe them");
            return FromJson(*contexts);
        })
        .def("_input_sources", [](const SourceSubstance& s) {
            const auto sources = RecordedMetadata(s, "input_sources").input_sources;
            if (!sources) throw ApiError("UnsupportedProcedural", "input_sources: the snapshot's recording did not observe them");
            return FromJson(*sources);
        })
        .def("_input_source", [](const SourceSubstance& s, const std::string& name) {
            const auto ref = ReadProcedural(s);
            RequireInput(s, name, "get_source");
            return InputSourceObject(ref, name);
        })
        .def("_set_input_colour", [](const SourceSubstance& s, const std::string& name, std::array<double, 3> rgb) {
            ReadProcedural(s);
            for (const double v : rgb) {
                if (!std::isfinite(v)) throw core::ValueError("a working colour must be finite");
            }
            RequireInput(s, name, "set_source");
            auto args = SourceArgs(s);
            args["input"] = name;
            args["working_colour"] = core::json::Array{rgb[0], rgb[1], rgb[2]};
            Mutate("source.SourceSubstance.set_source", args, [&](core::Edit& edit) {
                core::ProceduralInputSource plugged;
                plugged.working_colour = rgb;
                EditProcedural(edit, s).input_sources[name] = plugged;
            });
        })
        .def("_set_input_bitmap", [](const SourceSubstance& s, const std::string& name, const py::object& resource,
                                     const std::string& colour_space) {
            ReadProcedural(s);
            if (colour_space.empty()) throw core::ValueError("a plugged bitmap needs its colour space");
            RequireInput(s, name, "set_source");
            std::string sha256;
            {
                const auto project = Read();
                if (py::isinstance<py::str>(resource)) {
                    sha256 = resource.cast<std::string>();
                    if (!project->resources.contains(sha256)) ThrowResourceNotFound("no project resource " + sha256);
                } else {
                    sha256 = ResolveResource(*project, resource.cast<ResourceIdHandle>());
                }
            }
            auto args = SourceArgs(s);
            args["input"] = name;
            args["bitmap_sha256"] = sha256;
            args["colour_space"] = colour_space;
            Mutate("source.SourceSubstance.set_source", args, [&](core::Edit& edit) {
                core::ProceduralInputSource plugged;
                plugged.bitmap_sha256 = sha256;
                plugged.colour_space = colour_space;
                EditProcedural(edit, s).input_sources[name] = plugged;
            });
        })
        .def("_reset_input", [](const SourceSubstance& s, const std::string& name) {
            ReadProcedural(s);
            RequireInput(s, name, "reset_source");
            auto args = SourceArgs(s);
            args["input"] = name;
            Mutate("source.SourceSubstance.reset_source", args,
                   [&](core::Edit& edit) { EditProcedural(edit, s).input_sources.erase(name); });
        })
        .def("_remove_input", [](const SourceSubstance& s, const std::string& name) {
            ReadProcedural(s);
            RequireInput(s, name, "remove_source");
            auto args = SourceArgs(s);
            args["input"] = name;
            // The reference program's remove_source leaves a uniform black working colour (decision
            // 412, s63).
            Mutate("source.SourceSubstance.remove_source", args, [&](core::Edit& edit) {
                core::ProceduralInputSource plugged;
                plugged.working_colour = std::array<double, 3>{0.0, 0.0, 0.0};
                EditProcedural(edit, s).input_sources[name] = plugged;
            });
        })
        .def("apply_preset", [](const SourceSubstance& s, const std::string& name) {
            ReadProcedural(s);
            const store::SourceMetadata metadata = RecordedMetadata(s, "apply_preset");
            if (!metadata.presets || !metadata.preset_parameters) {
                throw ApiError("UnsupportedProcedural", "apply_preset: the snapshot's recording did not observe its presets");
            }
            // The reference program's own refusal (decision 412, s34), although the documentation
            // says nothing is done.
            if (!Listed(*metadata.presets, name)) {
                throw core::ValueError("Preset name '" + name + "' not found in preset list (case sensitive search).");
            }
            const auto found = metadata.preset_parameters->find(name);
            if (found == metadata.preset_parameters->end() || !std::holds_alternative<core::json::Object>(found->second.data)) {
                throw ApiError("UnsupportedProcedural", "apply_preset: the recording gave no parameters for '" + name + "'");
            }
            const core::json::Object parameters = std::get<core::json::Object>(found->second.data);
            auto args = SourceArgs(s);
            args["preset"] = name;
            Mutate("source.SourceSubstance.apply_preset", args, [&](core::Edit& edit) {
                auto& ref = EditProcedural(edit, s);
                ref.preset = name;
                ref.params = parameters;
            });
        });
    SealClass(substance);

    // ── Positions ───────────────────────────────────────────────────────────────────────────────
    py::class_<core::InsertPosition> position(m, "InsertPosition");
    position.def_static("from_textureset_stack", [](const StackHandle& stack) { return PositionFromStack(stack); })
        .def_static("above_node", [](const Node& node) { return core::InsertPosition::Above(node.uid); })
        .def_static("below_node", [](const Node& node) { return core::InsertPosition::Below(node.uid); })
        .def_static("inside_node",
                    [](const Node& node, core::NodeStack stack) { return core::InsertPosition::Inside(node.uid, stack); });
    SealClass(position);

    // ── Nodes ───────────────────────────────────────────────────────────────────────────────────
    py::class_<Node> node(m, "Node", "A layer or effect, by its persistent 64-bit uid.");
    node.def("uid", [](const Node& n) { return n.uid; })
        .def("get_type", [](const Node& n) { return Resolve(*Read(), n.uid).type(); })
        .def("get_name",
             [](const Node& n) {
                 const NodeInfo info = Resolve(*Read(), n.uid);
                 return info.layer ? info.layer->name : info.effect->name;
             })
        .def("set_name",
             [](const Node& n, const std::string& name) {
                 core::json::Object args = NodeArgs(n.uid);
                 args["name"] = name;
                 return Mutate("layerstack.Node.set_name", args, [&](core::Edit& edit) {
                     if (core::Layer* layer = core::FindLayer(edit.project(), n.uid)) layer->name = name;
                     else EditEffect(edit, n.uid).name = name;
                 });
             })
        .def("is_visible",
             [](const Node& n) {
                 const NodeInfo info = Resolve(*Read(), n.uid);
                 return info.layer ? info.layer->visible : info.effect->visible;
             })
        .def("set_visible",
             [](const Node& n, bool visible) {
                 core::json::Object args = NodeArgs(n.uid);
                 args["visible"] = visible;
                 return Mutate("layerstack.Node.set_visible", args, [&](core::Edit& edit) {
                     if (core::Layer* layer = core::FindLayer(edit.project(), n.uid)) layer->visible = visible;
                     else EditEffect(edit, n.uid).visible = visible;
                 });
             })
        .def("is_in_mask_stack", [](const Node& n) { return Resolve(*Read(), n.uid).in_mask(); })
        .def("has_blending", [](const Node& n) { return HasBlending(Resolve(*Read(), n.uid).type()); })
        .def(
            "get_blending_mode",
            [](const Node& n, const ChannelArg& channel) { return ReadBlending(Resolve(*Read(), n.uid), n.uid, channel).mode; },
            py::arg("channel") = py::none())
        .def(
            "set_blending_mode",
            [](const Node& n, core::BlendingMode mode, const ChannelArg& channel) {
                core::json::Object args = NodeArgs(n.uid, channel);
                args["blending_mode"] = std::string(core::ToString(mode));
                return Mutate("layerstack.Node.set_blending_mode", args,
                              [&](core::Edit& edit) { EditBlending(edit, n.uid, channel).mode = mode; });
            },
            py::arg("blending_mode"), py::arg("channel") = py::none())
        .def(
            "get_opacity",
            [](const Node& n, const ChannelArg& channel) { return ReadBlending(Resolve(*Read(), n.uid), n.uid, channel).opacity; },
            py::arg("channel") = py::none())
        .def(
            "set_opacity",
            [](const Node& n, double opacity, const ChannelArg& channel) {
                core::json::Object args = NodeArgs(n.uid, channel);
                args["opacity"] = opacity;
                return Mutate("layerstack.Node.set_opacity", args,
                              [&](core::Edit& edit) { EditBlending(edit, n.uid, channel).opacity = F32(opacity); });
            },
            py::arg("opacity"), py::arg("channel") = py::none())
        .def("get_stack",
             [](const Node& n) {
                 const NodeInfo info = Resolve(*Read(), n.uid);
                 return StackHandle{info.texture_set, info.stack};
             })
        .def("get_texture_set", [](const Node& n) { return TextureSetHandle{Resolve(*Read(), n.uid).texture_set}; })
        .def("get_parent",
             [](const Node& n) -> py::object {
                 const auto project = Read();
                 const NodeInfo info = Resolve(*project, n.uid);
                 return info.root ? py::none() : MakeNode(*project, info.owner);
             })
        // The reference program's next sibling is the node below, its previous sibling the node
        // above (`phase1-layer-navigation` s30-s43, both recordings); the lists are top first.
        .def("get_next_sibling",
             [](const Node& n) -> py::object {
                 const auto project = Read();
                 const NodeInfo info = Resolve(*project, n.uid);
                 const std::vector<Id> siblings = Siblings(*project, info);
                 if (info.index + 1 >= siblings.size()) return py::none();
                 return MakeNode(*project, siblings[info.index + 1]);
             })
        .def("get_previous_sibling",
             [](const Node& n) -> py::object {
                 const auto project = Read();
                 const NodeInfo info = Resolve(*project, n.uid);
                 if (info.index == 0) return py::none();
                 return MakeNode(*project, Siblings(*project, info)[info.index - 1]);
             })
        .def("__eq__", [](const Node& a, const py::object& b) { return py::isinstance<Node>(b) && a.uid == b.cast<const Node&>().uid; })
        .def("__hash__", [](const Node& n) { return py::hash(py::int_(n.uid)); })
        .def("__repr__", [](const py::object& self) {
            return py::str(py::type::of(self).attr("__name__")).cast<std::string>() + "(" +
                   std::to_string(self.cast<const Node&>().uid) + ")";
        });
    SealClass(node);

    py::class_<LayerNode, Node> layer(m, "LayerNode");
    layer.def("has_mask", [](const LayerNode& n) { return LayerOf(Resolve(*Read(), n.uid), n.uid).mask.has_value(); })
        .def("add_mask",
             [](const LayerNode& n, core::MaskBackground background) {
                 core::json::Object args = NodeArgs(n.uid);
                 args["background"] = std::string(core::ToString(background));
                 return Mutate("layerstack.LayerNode.add_mask", args, [&](core::Edit& edit) {
                     core::Layer& l = EditLayer(edit, n.uid);
                     if (l.mask) throw core::ValueError("layer " + std::to_string(n.uid) + " already has a mask");
                     core::Mask mask;
                     mask.background = background;
                     l.mask = std::move(mask);
                 });
             })
        .def("remove_mask",
             [](const LayerNode& n) {
                 return Mutate("layerstack.LayerNode.remove_mask", NodeArgs(n.uid), [&](core::Edit& edit) {
                     core::Layer& l = EditLayer(edit, n.uid);
                     if (!l.mask) throw core::ValueError("layer " + std::to_string(n.uid) + " has no mask");
                     l.mask.reset();
                 });
             })
        .def("get_mask_background",
             [](const LayerNode& n) {
                 const core::Layer& l = LayerOf(Resolve(*Read(), n.uid), n.uid);
                 if (!l.mask) throw core::ValueError("layer " + std::to_string(n.uid) + " has no mask");
                 return l.mask->background;
             })
        .def("set_mask_background",
             [](const LayerNode& n, core::MaskBackground background) {
                 core::json::Object args = NodeArgs(n.uid);
                 args["background"] = std::string(core::ToString(background));
                 return Mutate("layerstack.LayerNode.set_mask_background", args, [&](core::Edit& edit) {
                     core::Layer& l = EditLayer(edit, n.uid);
                     if (!l.mask) throw core::ValueError("layer " + std::to_string(n.uid) + " has no mask");
                     l.mask->background = background;
                 });
             })
        .def("is_mask_enabled",
             [](const LayerNode& n) {
                 const core::Layer& l = LayerOf(Resolve(*Read(), n.uid), n.uid);
                 if (!l.mask) throw core::ValueError("layer " + std::to_string(n.uid) + " has no mask");
                 return l.mask->enabled;
             })
        .def("enable_mask",
             [](const LayerNode& n, bool enabled) {
                 core::json::Object args = NodeArgs(n.uid);
                 args["enabled"] = enabled;
                 return Mutate("layerstack.LayerNode.enable_mask", args, [&](core::Edit& edit) {
                     core::Layer& l = EditLayer(edit, n.uid);
                     if (!l.mask) throw core::ValueError("layer " + std::to_string(n.uid) + " has no mask");
                     l.mask->enabled = enabled;
                 });
             })
        .def("content_effects",
             [](const LayerNode& n) {
                 const auto project = Read();
                 return Handles(*project, UidsOf(LayerOf(Resolve(*project, n.uid), n.uid).content_effects));
             })
        .def("mask_effects",
             [](const LayerNode& n) {
                 const auto project = Read();
                 const core::Layer& l = LayerOf(Resolve(*project, n.uid), n.uid);
                 return Handles(*project, l.mask ? UidsOf(l.mask->effects) : std::vector<Id>{});
             })
        .def("instances", [](const LayerNode& n) {
            const auto project = Read();
            Resolve(*project, n.uid);
            std::vector<Id> ids;
            core::ForEachNode(*project, [&](const core::NodeVisit& visit) {
                if (visit.layer && visit.layer->kind == core::LayerKind::instance && visit.layer->instance_source == n.uid) {
                    ids.push_back(visit.layer->uid);
                }
            });
            return Handles(*project, ids);
        });
    SealClass(layer);

    py::class_<EffectNode, Node> effect(m, "EffectNode");
    SealClass(effect);

    py::class_<FillLayerNode, LayerNode> fill_layer(m, "FillLayerNode");
    BindFillMethods(fill_layer);
    SealClass(fill_layer);
    py::class_<FillEffectNode, EffectNode> fill_effect(m, "FillEffectNode");
    BindFillMethods(fill_effect);
    SealClass(fill_effect);

    py::class_<GroupLayerNode, LayerNode> group(m, "GroupLayerNode");
    group
        .def("sub_layers",
             [](const GroupLayerNode& n) {
                 const auto project = Read();
                 return Handles(*project, UidsOf(LayerOf(Resolve(*project, n.uid), n.uid).children));
             })
        .def("is_collapsed", [](const GroupLayerNode& n) { return LayerOf(Resolve(*Read(), n.uid), n.uid).collapsed; })
        .def("set_collapsed", [](const GroupLayerNode& n, bool collapsed) {
            core::json::Object args = NodeArgs(n.uid);
            args["collapsed"] = collapsed;
            return Mutate("layerstack.GroupLayerNode.set_collapsed", args,
                          [&](core::Edit& edit) { EditLayer(edit, n.uid).collapsed = collapsed; });
        });
    SealClass(group);

    py::class_<InstanceLayerNode, LayerNode> instance(m, "InstanceLayerNode");
    instance.def("instance_source", [](const InstanceLayerNode& n) {
        const auto project = Read();
        return MakeNode(*project, LayerOf(Resolve(*project, n.uid), n.uid).instance_source);
    });
    SealClass(instance);

    py::class_<LevelsEffectNode, EffectNode> levels_node(m, "LevelsEffectNode");
    levels_node
        .def_property(
            "affected_channel",
            [](const LevelsEffectNode& n) -> py::object {
                const NodeInfo info = Resolve(*Read(), n.uid);
                if (!info.effect->levels || !info.effect->levels->affected_channel) return py::none();
                return py::cast(*info.effect->levels->affected_channel);
            },
            [](const LevelsEffectNode& n, ChannelType channel) {
                core::json::Object args = NodeArgs(n.uid);
                args["affected_channel"] = std::string(core::ToString(channel));
                Mutate("layerstack.LevelsEffectNode.affected_channel", args,
                       [&](core::Edit& edit) { SetAffectedChannel(edit, n.uid, channel); });
            })
        .def("get_parameters",
             [](const LevelsEffectNode& n) -> py::object {
                 const auto project = Read();
                 const NodeInfo info = Resolve(*project, n.uid);
                 const core::LevelsParams* params = info.effect->levels ? &*info.effect->levels : nullptr;
                 // One component on an RGB channel holds for all three, as the evaluator reads it.
                 const auto component = [&](std::size_t i) {
                     if (params == nullptr || params->components.empty()) return core::LevelsComponent{};
                     return params->components[params->components.size() == 3 ? i : 0];
                 };
                 if (RgbChannel(*project, info, params)) {
                     LevelsParamsRGB out;
                     for (std::size_t i = 0; i < 3; ++i) {
                         const core::LevelsComponent c = component(i);
                         out.input_min[i] = c.input_min;
                         out.input_max[i] = c.input_max;
                         out.gamma[i] = c.gamma;
                         out.output_min[i] = c.output_min;
                         out.output_max[i] = c.output_max;
                     }
                     out.clamp = component(0).clamp;
                     return py::cast(out);
                 }
                 const core::LevelsComponent c = component(0);
                 return py::cast(LevelsParamsMono{c.input_min, c.input_max, c.gamma, c.output_min, c.output_max, c.clamp});
             })
        .def("set_parameters", [](const LevelsEffectNode& n, const py::object& value) {
            std::vector<core::LevelsComponent> components;
            if (py::isinstance<LevelsParamsMono>(value)) {
                const auto p = value.cast<LevelsParamsMono>();
                components.push_back(Component(p.input_min, p.input_max, p.gamma, p.output_min, p.output_max, p.clamp));
            } else if (py::isinstance<LevelsParamsRGB>(value)) {
                const auto p = value.cast<LevelsParamsRGB>();
                for (std::size_t i = 0; i < 3; ++i) {
                    components.push_back(Component(p.input_min[i], p.input_max[i], p.gamma[i], p.output_min[i],
                                                   p.output_max[i], p.clamp));
                }
            } else {
                throw py::type_error("parameters must be levels.LevelsParamsMono or levels.LevelsParamsRGB");
            }
            core::json::Array json;
            for (const core::LevelsComponent& c : components) {
                json.push_back(core::json::Object{{"clamp", c.clamp}, {"gamma", c.gamma}, {"input_max", c.input_max},
                                                  {"input_min", c.input_min}, {"output_max", c.output_max},
                                                  {"output_min", c.output_min}});
            }
            core::json::Object args = NodeArgs(n.uid);
            args["components"] = json;
            return Mutate("layerstack.LevelsEffectNode.set_parameters", args, [&](core::Edit& edit) {
                core::Effect& e = EditEffect(edit, n.uid);
                if (!e.levels) e.levels = core::LevelsParams{};
                // RGB parameters on a mono channel or a mask keep their mean (`phase1-levels-params`).
                const bool rgb = RgbChannel(edit.project(), Resolve(edit.project(), n.uid), &*e.levels);
                e.levels->components = components.size() == 3 && !rgb
                                           ? std::vector<core::LevelsComponent>{MonoOf(components)}
                                           : components;
            });
        });
    SealClass(levels_node);

    // The node kinds outside the Phase 1 subset keep their classes (handles of opened projects).
    SealClass(py::class_<PaintLayerNode, LayerNode>(m, "PaintLayerNode"));
    SealClass(py::class_<PaintEffectNode, EffectNode>(m, "PaintEffectNode"));
    // get_source() of a stored generator or filter effect: the procedural, or None (python-doc).
    // Their insertion and set_source/remove_source stay release gaps (phase3.3_procedural-families).
    const auto effect_source = [](const Node& n) -> py::object {
        // One open project and one read of it: the handle's lease is captured from what it resolves.
        const std::shared_ptr<OpenProject> open = Session::Get().Current();
        const std::shared_ptr<const core::Project> project = Session::Get().ReadProjectOf(open);
        const core::Effect& effect = ProceduralEffectOf(Resolve(*project, n.uid), n.uid);
        if (!effect.procedural) return py::none();
        SourceSubstance handle{n.uid, std::nullopt, true};
        handle.origin_reserved = core::IsObservationAsset(effect.procedural->asset);
        if (handle.origin_reserved && effect.kind == core::EffectKind::filter) {
            handle.lease = LeaseOf(open, *project, n.uid, *effect.procedural);
        }
        return py::cast(handle);
    };
    SealClass(py::class_<GeneratorEffectNode, EffectNode>(m, "GeneratorEffectNode").def("get_source", effect_source));
    SealClass(py::class_<FilterEffectNode, EffectNode>(m, "FilterEffectNode").def("get_source", effect_source));
    SealClass(py::class_<CompareMaskEffectNode, EffectNode>(m, "CompareMaskEffectNode"));
    py::class_<ColorSelectionEffectNode, EffectNode> selection_node(m, "ColorSelectionEffectNode");
    selection_node
        .def(
            "get_parameters",
            [](const ColorSelectionEffectNode& n) {
                const auto project = Read();
                const auto read = evaluator::ColourSelection::Read(SelectionOf(Resolve(*project, n.uid), n.uid).color_selection, n.uid);
                if (!read) throw core::ValueError(read.error().Describe());
                return FromJson(read->Write());
            },
            "The parameters as a dict: background_color, colors (RGB triples), hardness, id_mask (the SHA-256 of a "
            "project image, or None for the set's ID mesh map), output_value and tolerance.")
        .def(
            "set_parameters",
            [](const ColorSelectionEffectNode& n, const py::dict& parameters) {
                const core::json::Value given = ToJson(parameters);
                core::json::Object args = NodeArgs(n.uid);
                args["parameters"] = given;
                return Mutate("layerstack.ColorSelectionEffectNode.set_parameters", args, [&](core::Edit& edit) {
                    SelectionOf(Resolve(edit.project(), n.uid), n.uid);
                    core::json::Object stored = EditEffect(edit, n.uid).color_selection.value_or(core::json::Object{});
                    for (const auto& [name, value] : std::get<core::json::Object>(given.data)) stored[name] = value;
                    const auto read = evaluator::ColourSelection::Read(stored, n.uid);
                    if (!read) throw core::ValueError(read.error().Describe());
                    if (read->id_mask && !edit.project().resources.contains(*read->id_mask)) {
                        throw core::ValueError("id_mask names no project resource");
                    }
                    EditEffect(edit, n.uid).color_selection = read->Write();
                });
            },
            py::arg("parameters"),
            "Sets the parameters a dict names (see get_parameters); only a production project evaluates the effect "
            "(decision 433).");
    SealClass(selection_node);
    SealClass(py::class_<AnchorPointEffectNode, EffectNode>(m, "AnchorPointEffectNode"));

    // ── Navigation ──────────────────────────────────────────────────────────────────────────────
    m.def(
        "get_root_layer_nodes",
        [](const std::optional<StackHandle>& stack) {
            const auto project = Read();
            return Handles(*project, UidsOf(ResolveStack(*project, StackOrActive(stack)).root_layers));
        },
        py::arg("stack") = py::none());
    m.def("get_node_by_uid", [](Id uid) { return MakeNode(*Read(), uid); }, py::arg("node_id"));
    m.def(
        "get_node_by_name",
        [](const std::string& name, const std::optional<StackHandle>& stack, const std::optional<Node>& parent,
           core::NodeStack node_stack) -> py::object {
            const auto project = Read();
            const StackHandle s = StackOrActive(stack);
            const core::NameScope scope{s.texture_set, s.stack, parent ? parent->uid : core::kNoId, node_stack};
            const std::optional<Id> found = core::ResolveName(*project, scope, name);
            return found ? MakeNode(*project, *found) : py::none();
        },
        py::arg("name"), py::arg("stack") = py::none(), py::arg("parent") = py::none(),
        py::arg("node_stack") = core::NodeStack::Substack,
        "LAY-06: the one node named `name` in the list of `parent` (`node_stack`), or among the root layers of "
        "`stack` (the active stack by default); None when there is none; AmbiguousNameError (a ValueError listing "
        "every candidate id) when several match.");
    m.def(
        "find_nodes_by_name",
        [](const std::string& name) {
            const auto project = Read();
            return Handles(*project, core::FindAllByName(*project, name));
        },
        py::arg("name"), "Every layer and effect of the project named `name`, in tree order.");

    // ── Edition ─────────────────────────────────────────────────────────────────────────────────
    const auto insert = [&m](const char* name, core::NodeType layer_type, std::optional<core::NodeType> effect_type) {
        m.def(
            name,
            [name, layer_type, effect_type](const core::InsertPosition& position, std::optional<std::string> node_name) {
                core::NodeType type = layer_type;
                if (effect_type) {
                    // The reference program's insert_fill / insert_paint insert an effect inside or
                    // beside an effect.
                    const auto project = Read();
                    const bool effect_position =
                        (position.kind == core::InsertPosition::Kind::InsideNode && position.node_stack != core::NodeStack::Substack) ||
                        ((position.kind == core::InsertPosition::Kind::AboveNode ||
                          position.kind == core::InsertPosition::Kind::BelowNode) &&
                         Resolve(*project, position.node).effect != nullptr);
                    if (effect_position) type = *effect_type;
                }
                const bool named = node_name.has_value();
                return Insert(std::string("layerstack.") + name, position, type, node_name, core::kNoId,
                              [named](core::Edit& edit, Id uid) { InsertDefaults(edit, uid, named); });
            },
            py::arg("position"), py::arg("name") = py::none());
    };
    insert("insert_fill", core::NodeType::FillLayer, core::NodeType::FillEffect);
    insert("insert_paint", core::NodeType::PaintLayer, core::NodeType::PaintEffect);
    insert("insert_group", core::NodeType::GroupLayer, std::nullopt);
    insert("insert_levels_effect", core::NodeType::LevelsEffect, std::nullopt);
    insert("insert_compare_mask_effect", core::NodeType::CompareMaskEffect, std::nullopt);
    insert("insert_color_selection_effect", core::NodeType::ColorSelectionEffect, std::nullopt);
    insert("insert_anchor_point_effect", core::NodeType::AnchorPointEffect, std::nullopt);
    m.def(
        "instantiate",
        [](const core::InsertPosition& position, const LayerNode& source, std::optional<std::string> name) {
            return Insert("layerstack.instantiate", position, core::NodeType::InstanceLayer, name, source.uid);
        },
        py::arg("position"), py::arg("layer"), py::arg("name") = py::none());
    m.def(
        "insert_production_mask",
        [](const core::InsertPosition& position, const std::string& asset, std::optional<std::string> name) {
            std::string replaces;
            for (const evaluator::ProductionMask& mask : evaluator::ProductionMasks()) {
                if (mask.Asset() == asset) replaces = mask.replaces;
            }
            if (replaces.empty()) throw core::ValueError("no own mask '" + asset + "' (resource._production_assets())");
            return Insert("layerstack.insert_production_mask", position, core::NodeType::GeneratorEffect, name,
                          core::kNoId, [&](core::Edit& edit, Id uid) {
                              core::Effect& effect = EditEffect(edit, uid);
                              if (!name) effect.name = replaces;
                              core::ProceduralRef ref;
                              ref.asset = asset;
                              effect.procedural = ref;
                              effect.preset_ref = core::PresetRef{core::PresetKind::smart_mask, asset, {}};
                          });
        },
        py::arg("position"), py::arg("asset"), py::arg("name") = py::none(),
        "Inserts one of UzPainter's own masks (`uzasset://production-mask/...`) in a mask stack as one generator "
        "effect, which only a production project evaluates (decision 433).");
    m.def(
        "insert_production_effect",
        [](const core::InsertPosition& position, const std::string& asset, std::optional<std::string> name) {
            const evaluator::OwnEffect* own = evaluator::OwnEffectOf(asset);
            if (own == nullptr) throw core::ValueError("no own effect '" + asset + "' (resource._production_assets())");
            const core::NodeType type = own->family == evaluator::kProductionFilterFamily ? core::NodeType::FilterEffect
                                                                                          : core::NodeType::GeneratorEffect;
            return Insert("layerstack.insert_production_effect", position, type, name, core::kNoId,
                          [&](core::Edit& edit, Id uid) {
                              core::Effect& effect = EditEffect(edit, uid);
                              if (!name) effect.name = own->replaces;
                              core::ProceduralRef ref;
                              ref.asset = asset;
                              effect.procedural = ref;
                          });
        },
        py::arg("position"), py::arg("asset"), py::arg("name") = py::none(),
        "Inserts UzPainter's own generator (`uzasset://production-generator/...`) or filter "
        "(`uzasset://production-filter/...`) in a mask stack, which only a production project evaluates "
        "(decision 435).");
    m.def(
        "insert_smart_preset",
        [](const core::InsertPosition& position, const std::string& path, const std::optional<std::string>& name,
           bool keep_size, const std::map<std::string, std::string>& slots) -> py::object {
            const std::shared_ptr<OpenProject> open = Session::Get().Current();
            SmartPreset preset;
            SlotImages images;
            double scale = 1.0;
            {
                py::gil_scoped_release release;
                preset = ReadSmartPreset(PathFromUtf8(path));
                for (const auto& [key, file] : slots) images.emplace(key, ReadResourceFile(file, ResourceUsage::TEXTURE, std::nullopt));
                if (keep_size) scale = SmartPresetScale(preset, *Session::Get().ReadProjectOf(open), *open->store);
            }
            core::json::Object args = PositionArgs(position);
            args["asset"] = preset.Asset();
            args["digest"] = preset.Digest();
            args["triplanar_scale"] = scale;
            if (name) args["name"] = *name;
            if (!slots.empty()) {
                core::json::Object given;
                for (const auto& [key, file] : slots) given[key] = file;
                args["slots"] = std::move(given);
            }
            std::vector<Id> nodes;
            Mutate("layerstack.insert_smart_preset", args, [&](core::Edit& edit) {
                InsertSmartPreset(edit, *open->store, position, preset, name, scale, images);
                for (const core::json::Value& uid : std::get<core::json::Array>(edit.returned().at("nodes").data)) {
                    nodes.push_back(static_cast<Id>(std::get<std::int64_t>(uid.data)));
                }
            });
            const auto project = Read();
            if (preset.group) return MakeNode(*project, nodes.front());
            return Handles(*project, nodes);
        },
        py::arg("position"), py::arg("path"), py::arg("name") = py::none(), py::arg("keep_size") = false,
        py::arg("slots") = std::map<std::string, std::string>{},
        "Inserts the smart preset of a folder `export_smart_preset` wrote, in one transaction: a smart material as a "
        "group of ordinary layers, which it returns; a smart mask as the effects of a mask stack, returned lowest "
        "first. `keep_size` keeps the size of its Triplanar details on this project's mesh. `slots`: a PNG file for each "
        "mask the material leaves open, {key: path}; `open_slots` says which are still open.");
    m.def(
        "open_slots",
        [](const LayerNode& layer) {
            const auto project = Read();
            const core::Layer* found = nullptr;
            core::ForEachNode(*project, [&](const core::NodeVisit& visit) {
                if (visit.layer && visit.layer->uid == layer.uid) found = visit.layer;
            });
            if (!found) throw core::ValueError("node " + std::to_string(layer.uid) + " is not a layer of the project");
            return OpenSlots(*found);
        },
        py::arg("layer"),
        "The slots of a layer and of the layers inside it that are still open, {key: [layer names]}: layers named "
        "`[slot <key>] ...` whose black mask has no effect, so they paint nothing.");
    m.def(
        "export_smart_preset",
        [](const LayerNode& layer, const std::string& path, const std::string& kind, const std::optional<std::string>& name,
           const std::string& version, bool overwrite, std::optional<double> extent_cm) {
            const std::optional<core::PresetKind> preset_kind = core::FromString<core::PresetKind>(kind);
            if (!preset_kind) throw core::ValueError("kind is smart_material or smart_mask, not '" + kind + "'");
            const std::shared_ptr<OpenProject> open = Session::Get().Current();
            core::json::Object report;
            {
                py::gil_scoped_release release;
                report = ExportSmartPreset(*Session::Get().ReadProjectOf(open), *open->store, layer.uid, PathFromUtf8(path),
                                           {*preset_kind, name, version, overwrite, extent_cm});
            }
            return FromJson(report);
        },
        py::arg("layer"), py::arg("path"), py::arg("kind") = "smart_material", py::arg("name") = py::none(),
        py::arg("version") = "1", py::arg("overwrite") = false, py::arg("extent_cm") = py::none(),
        "Writes a group (`smart_material`) or the mask effects of a layer (`smart_mask`) as a folder "
        "`insert_smart_preset` reads in any project: the recipe and the images it binds. Changes nothing in this one. "
        "`extent_cm`: the longest side of the painted mesh, for a file that does not say its unit (OBJ).");
    m.def(
        "apply_palette",
        [](const py::object& palette) {
            core::json::Value given;
            std::filesystem::path folder;
            if (py::isinstance<py::dict>(palette)) {
                given = ToJson(palette);
            } else {
                const std::filesystem::path path = PathFromUtf8(py::cast<std::string>(py::str(palette)));
                given = core::json::Parse(uv::ReadFile(path));
                folder = path.parent_path();
            }
            const std::shared_ptr<OpenProject> open = Session::Get().Current();
            PalettePlan plan;
            {
                py::gil_scoped_release release;
                plan = PlanPalette(given, folder, *Session::Get().ReadProjectOf(open), *open->store);
            }
            CallResult result = Mutate("layerstack.apply_palette", core::json::Object{{"palette", given}},
                                       [&](core::Edit& edit) { ApplyPalette(edit, *open->store, plan); });
            result.returned["palette"] = plan.report;
            return result;
        },
        py::arg("palette"),
        "Changes the colours of the project's layers from a palette, a dictionary or the path of its file (src/python/PALETTE.md): "
        "a colour, a hue shift, a ramp or an image per layer, a shift per group, light, opacity. Every name is checked first. "
        "`returned[\"palette\"]` lists the layers changed and the ones whose colour could not be shifted.");
    m.def(
        "apply_smart",
        [](const py::dict& config, const std::optional<StackHandle>& stack) {
            const core::json::Object given = std::get<core::json::Object>(ToJson(config).data);
            StackHandle target = StackOrActive(stack);
            const auto named = given.find("texture_set");
            if (!stack && named != given.end() && named->second.IsString()) {
                const std::string& name = std::get<std::string>(named->second.data);
                const auto project = Read();
                const auto set = std::find_if(project->texture_sets.begin(), project->texture_sets.end(),
                                              [&name](const core::TextureSet& t) { return t.name == name; });
                if (set == project->texture_sets.end()) throw core::ValueError("no texture set named '" + name + "'");
                target = {set->id, set->stacks.front().id};
            }
            const std::shared_ptr<OpenProject> open = Session::Get().Current();
            const core::json::Object args{{"config", given},
                                          {"texture_set", static_cast<std::int64_t>(target.texture_set)},
                                          {"stack_id", static_cast<std::int64_t>(target.stack)}};
            core::json::Object report;
            CallResult result = Mutate("layerstack.apply_smart", args, [&](core::Edit& edit) {
                report = ApplySmart(edit, *open->store, given, target.texture_set, target.stack);
                edit.returned()["smart"] = report;
            });
            result.returned["smart"] = report;
            return result;
        },
        py::arg("config"), py::arg("stack") = py::none(),
        "Rebuilds the root fills named \"SM ...\" of a stack (the one given, else that of the configuration's "
        "`texture_set`, else the active one) from a smart configuration (`painter_layer_stack.py smart`), in one "
        "transaction. The Result's `returned['smart']` lists the layers, the root names and the deleted nodes.");
    for (const char* name : {"insert_generator_effect", "insert_filter_effect", "insert_smart_material", "insert_smart_mask"}) {
        m.def(name, [name](const py::args&, const py::kwargs&) -> py::object {
            throw ApiError("UnsupportedProcedural", std::string(name) +
                                                        ": procedural content and smart presets are release gaps "
                                                        "(phase3.3_procedural-families, phase3.6_smart-presets-projections)");
        });
    }
    m.def("delete_node", [](const Node& n) {
        return Mutate("layerstack.delete_node", NodeArgs(n.uid), [&](core::Edit& edit) { RemoveNode(edit.project(), n.uid); });
    });

    m.def(
        "sync_stack",
        [](const py::object& stack_json, const std::string& masks_dir, const std::optional<StackHandle>& stack,
           const std::vector<std::string>& keep_visible, std::optional<std::string> stack_key) {
            core::json::Value document;
            std::string source_name = "<dict>";
            if (py::isinstance<py::dict>(stack_json)) {
                document = ToJson(stack_json);
            } else {
                const std::string path = py::str(stack_json).cast<std::string>();
                std::ifstream file(PathFromUtf8(path), std::ios::binary);
                if (!file) throw core::ValueError("sync_stack: cannot read " + path);
                document = core::json::Parse(std::string{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()});
                source_name = path;
            }
            if (stack_key) {
                // `a.b`: the object under key a, then b (painter_layer_stack.py --stack-key).
                std::string rest = *stack_key;
                while (!rest.empty()) {
                    const std::size_t dot = rest.find('.');
                    const std::string key = rest.substr(0, dot);
                    rest = dot == std::string::npos ? "" : rest.substr(dot + 1);
                    if (!document.IsObject() || !std::get<core::json::Object>(document.data).contains(key)) {
                        throw core::ValueError("sync_stack: " + source_name + " has no key '" + *stack_key + "'");
                    }
                    core::json::Value inner = std::get<core::json::Object>(document.data).at(key);
                    document = std::move(inner);
                }
            }
            if (!document.IsObject()) throw core::ValueError("sync_stack: the stack is not a JSON object");
            const core::json::Object object = std::get<core::json::Object>(document.data);
            const StackHandle target = StackOrActive(stack);
            const std::shared_ptr<OpenProject> project = Session::Get().Current();
            const std::filesystem::path dir = PathFromUtf8(masks_dir);
            SyncOptions options{target.texture_set, target.stack, keep_visible, "", std::nullopt};
            core::json::Array keep;
            for (const std::string& k : keep_visible) keep.push_back(k);
            core::json::Object args{{"stack", object}, {"keep_visible", keep},
                                    {"texture_set", static_cast<std::int64_t>(target.texture_set)},
                                    {"stack_id", static_cast<std::int64_t>(target.stack)}};
            core::json::Object report;
            CallResult result = Mutate("layerstack.sync_stack", args, [&](core::Edit& edit) {
                report = SyncStack(edit, *project->store, object, MaskImageReader(dir), options);
                edit.returned()["sync"] = report;
            });
            result.returned["sync"] = report;
            return result;
        },
        py::arg("stack_json"), py::arg("masks_dir"), py::arg("stack") = py::none(),
        py::arg("keep_visible") = std::vector<std::string>{}, py::arg("stack_key") = py::none(),
        "LAY-07: rebuilds the root group the stack JSON names from it and the PNG images of masks_dir, in one "
        "transaction; every other visible root layer is hidden, never deleted, unless its name starts with a "
        "keep_visible prefix. The Result's `returned['sync']` lists the groups, layers, imports and hidden nodes.");
}

}  // namespace uzp::python
