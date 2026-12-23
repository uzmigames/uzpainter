#pragma once

// Palettes (`src/python/PALETTE.md`): the colours of a painted project changed from one file, by the
// names of its groups and layers, as a variant of a finished creature needs. Shared by
// `uzpainter.layerstack.apply_palette`, the worker's `apply_palette` and `UzPainter.exe recolor`.
//
// A palette is read and checked against the project before the transaction, with every wrong name in
// one message; applying it is one transaction.

#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "python/edits.h"
#include "store/project_store.h"
#include "uzp_core/manifest/json.h"
#include "uzp_core/transaction/transaction.h"
#include "uzp_core/types/enums.h"
#include "uzp_core/types/ids.h"
#include "uzp_core/types/project.h"

namespace uzp::python {

inline constexpr const char* kPaletteSchema = "uzpainter/palette/1";

using Rgb = std::array<double, 3>;  ///< sRGB as stored, 0 to 1

/// Turns a colour in OKLCh: `hue` degrees are added, `chroma` and `lightness` multiply.
struct PaletteShift {
    double hue = 0.0, chroma = 1.0, lightness = 1.0;
};
/// Reads a colour off a list of stops by its OKLab lightness, or by its chroma (0.32 is 1).
struct PaletteRamp {
    bool by_chroma = false;
    std::vector<std::pair<double, Rgb>> stops;  ///< rising positions, at least two
};
struct PaletteImage {
    ResourceFile file;
};
using PaletteRule = std::variant<Rgb, PaletteShift, PaletteRamp, PaletteImage>;

/// `rule` on one colour. An image has no colour of its own: do not ask.
Rgb Recoloured(const PaletteRule& rule, const Rgb& colour);

/// What a palette does to one source of one fill.
struct PaletteChange {
    core::Id uid = core::kNoId;  ///< a fill layer or a fill effect of a content stack
    std::string name;            ///< of the layer
    core::ChannelType channel = core::ChannelType::BaseColor;
    std::variant<Rgb, ResourceFile> source;               ///< a colour or a new image
    std::optional<std::string> group;                     ///< the resource group of the new image
    std::string color_space;                              ///< of an image
    bool activate = false;                                ///< the layer did not write the channel
};

struct PalettePlan {
    std::string name;
    std::vector<PaletteChange> changes;
    std::vector<std::pair<core::Id, std::map<core::ChannelType, double>>> opacities;
    std::vector<std::pair<core::Id, bool>> visible;
    core::json::Object report;  ///< {schema, name, changed [{group?, layer, channels}], kept [names], images}
};

/// Reads `palette` against `project`: `ValueError` for a palette that is malformed or names a texture
/// set, group or layer the project does not have, all of them in one message. Files are relative to
/// `folder`. Makes the new images, so nothing slow is left for the transaction.
PalettePlan PlanPalette(const core::json::Value& palette, const std::filesystem::path& folder, const core::Project& project,
                        store::ProjectStore& store);

/// Applies `plan` in `edit`; `returned.palette` is its report.
void ApplyPalette(core::Edit& edit, store::ProjectStore& store, const PalettePlan& plan);

}  // namespace uzp::python
