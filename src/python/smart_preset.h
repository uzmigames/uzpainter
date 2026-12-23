#pragma once

// Portable smart presets (LAY-11; docs/architecture/05-procedural-content.md §3, task
// phase3.5_smart-material-recipes items 2.1, 2.3-2.5, decision 438) and the `apply_smart` recipe.
//
// A smart preset is a folder that carries a group of layers (a smart material) or the effects of a
// mask (a smart mask) from one project into another:
//
//   <folder>/smart-preset.json            the recipe
//   <folder>/resources/<sha256>.<ext>     every image the recipe binds, by its content hash
//
// `smart-preset.json` (canonical JSON, schema `uzpainter/smart-preset/1`):
//
//   schema, kind ("smart_material" | "smart_mask"), id, name, version
//   requires      what the target project must have: `channels` (the channels the active content
//                 writes), `color_management` ("legacy" | "ocio"), `normal_map_format` (only when an
//                 image feeds the Normal channel), `assets` (every procedural asset named) and
//                 `evaluator_profile`, the profile of the project it was made in
//   extent_cm     the longest side of the mesh it was made on, in centimetres; only when a node has
//                 a Triplanar projection, whose scale 1 is one tile per that side. The export can
//                 state it: an OBJ has no unit, and one written in metres reads 100 times smaller
//   resources     [{sha256, size, name, mime, usage, color_space, group?}], sorted
//   provenance    {application, texture_set, node}
//   root          the group (`core::LayerToJson`), of a smart material
//   effects       the mask effects, top first (`core::EffectToJson`), of a smart mask
//
// Node ids are 1, 2, ... in tree order, and nothing in the file depends on the machine, the path or
// the time, so exporting the same group twice gives the same bytes. Unknown keys of the top level
// are ignored; those of a node are kept.
//
// A layer named `[slot <key>] <label>` whose mask is black and has no effect is a slot: a mask that
// only the target can give, as the roots of its teeth. The insertion takes an image per key; a slot
// without one stays black, so its layer paints nothing, and is reported.
//
// What a folder cannot carry is refused when it is written: painted planes, geometry masks (mesh and
// UV-tile names of one model) and references to nodes outside the preset. The mesh maps a mask
// reads are the target's own.

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "python/edits.h"
#include "store/project_store.h"
#include "uzp_core/manifest/json.h"
#include "uzp_core/transaction/transaction.h"
#include "uzp_core/types/enums.h"
#include "uzp_core/types/ids.h"
#include "uzp_core/types/layers.h"
#include "uzp_core/types/project.h"

namespace uzp::python {

inline constexpr std::string_view kSmartPresetSchema = "uzpainter/smart-preset/1";
inline constexpr std::string_view kSmartPresetFile = "smart-preset.json";

/// A smart preset, read from its folder or taken from a project.
struct SmartPreset {
    struct Resource {
        std::string sha256, name, mime, usage, color_space;
        std::optional<std::string> group;

        auto operator<=>(const Resource&) const = default;
    };

    core::PresetKind kind = core::PresetKind::smart_material;
    std::string id, name, version;
    std::string evaluator_profile;
    bool ocio = false;
    std::optional<core::NormalMapFormat> normal_map_format;
    std::set<core::ChannelType> channels;
    std::optional<double> extent_cm;
    std::optional<core::Layer> group;    // smart_material
    std::vector<core::Effect> effects;   // smart_mask, top first
    std::set<Resource> resources;
    std::map<std::string, std::string> bytes;  // by SHA-256

    /// `uzasset://smart-material/<id>@<version>` or `uzasset://smart-mask/...`: what the inserted
    /// nodes' `preset_ref` names.
    std::string Asset() const;
    /// The SHA-256 of the canonical JSON of its kind and nodes, `preset_ref.digest`.
    std::string Digest() const;
};

struct SmartExportOptions {
    core::PresetKind kind = core::PresetKind::smart_material;
    /// The preset's name; the group's or layer's when absent. Its id is the name in lower case,
    /// every run of other characters than letters and digits an underscore.
    std::optional<std::string> name;
    std::string version = "1";
    /// Replaces the preset the folder already holds; `ValueError` without it. Only the files that
    /// preset names are removed: any other file of the folder stays.
    bool overwrite = false;
    /// The longest side of the mesh in centimetres, instead of the one its file says (`extent_cm`).
    std::optional<double> extent_cm;
};

/// Writes the group `layer` (a smart material) or the mask of `layer` (a smart mask) of `project`
/// to `folder`, made when absent; the recipe goes last, by a rename. Returns {path, asset, digest,
/// kind, name, channels, assets, resources [{name, sha256}], extent_cm?}. `ValueError` before
/// anything is written for a node that is neither, an empty one and what a folder cannot carry.
core::json::Object ExportSmartPreset(const core::Project& project, store::ProjectStore& store, core::Id layer,
                                     const std::filesystem::path& folder, const SmartExportOptions& options);

/// Reads and checks a folder: `ValueError` naming the file for one that is missing or malformed, and
/// for an image whose bytes are not the ones the recipe names.
SmartPreset ReadSmartPreset(const std::filesystem::path& folder);

/// The longest side of the project's mesh, in centimetres. Re-derives the mesh: call it before the
/// transaction.
double ExtentCm(const core::Project& project, store::ProjectStore& store);

/// What the Triplanar scales of `preset` are multiplied by to keep the size of its details on the
/// mesh of `project`: the longest side of that mesh over the one the preset was made on, and 1 when
/// it has no such projection. Re-derives the mesh: call it before the transaction.
double SmartPresetScale(const SmartPreset& preset, const core::Project& project, store::ProjectStore& store);

/// The open slots (above) of `layer` and of the layers inside it: the names of the layers, by key.
std::map<std::string, std::vector<std::string>> OpenSlots(const core::Layer& layer);

/// The images of the slots, by key.
using SlotImages = std::map<std::string, ResourceFile>;

/// Inserts `preset` at `position` with new ids, its images imported under their names, each root
/// node's `preset_ref` naming it, in the caller's transaction. A smart material goes among layers
/// and takes `name` instead of its own; a group of that name already in the list is returned
/// instead, as every named insert does. Each layer of a slot gets its image of `slots` in its mask. A smart mask goes in a mask stack. Records `returned.node`
/// (the group, or the lowest effect), `returned.nodes` and `returned.created`, and, of a smart
/// material, `returned.slots`: the keys `filled` and those still `open`. `returned.detail_scale` is
/// `triplanar_scale` when it is not 1.
///
/// `ValueError` for a position of the other kind, an image of a slot the preset does not have, a channel the stack lacks, another colour
/// management and another normal-map convention; `UnsupportedProcedural` for an asset the project
/// cannot evaluate.
void InsertSmartPreset(core::Edit& edit, store::ProjectStore& store, const core::InsertPosition& position,
                       const SmartPreset& preset, const std::optional<std::string>& name, double triplanar_scale,
                       const SlotImages& slots);

/// One of UzPainter's own smart masks or grunges as the mask of a layer.
struct SmartMaskSpec {
    std::string name;
    std::string asset;
    bool grunge = false;
    double tiling = 4.0;  ///< tiles along the mesh's longest side, of a grunge
    core::json::Object params;
    std::optional<std::array<double, 3>> levels;  ///< in_min, in_max, gamma
};

/// Reads `{"type": "smart_mask" | "grunge", "name", "tiling"?, "params"?, "levels"?}` (`ApplySmart`):
/// `ValueError` for one that is malformed, `UnsupportedProcedural` for a name UzPainter has no own asset for.
SmartMaskSpec ReadSmartMask(const core::json::Object& given, const std::string& where);

/// Gives the layer `uid` a black mask with the nodes of `mask`; returns their ids.
std::vector<core::Id> InsertSmartMask(core::Edit& edit, core::Id uid, const SmartMaskSpec& mask);

/// `painter_layer_stack.py smart`: rebuilds the root fills whose names start with "SM " from
///
///   {"layers": [{"name", "color"?: [r, g, b] sRGB 0-255, "rough"?, "height"?, "op"?, "blend"?,
///                "mask"?: {"type": "smart_mask" | "grunge", "name", "tiling"?, "params"?,
///                          "levels"?: [in_min, in_max, gamma?]}}]}
///
/// bottom to top, below every other root layer: the earlier "SM " layers and "Layer 1" go first. A
/// layer writes exactly the channels it names; `op` is its opacity on each, `blend` the BaseColor
/// mode, and Height adds. A smart mask or grunge is UzPainter's own of that name, a grunge in a
/// Triplanar projection of `tiling` (4 when absent) tiles. Unknown keys are ignored, as the script
/// ignores them. Returns {layers [{name, uid, smart_mask?, grunge?}], roots [names], deleted [uids]}.
core::json::Object ApplySmart(core::Edit& edit, store::ProjectStore& store, const core::json::Object& config,
                              core::Id texture_set, core::Id stack);

}  // namespace uzp::python
