#pragma once

// The ID map of a mesh: its small patches, which are mostly wrong labels, and a repaired copy (`SURFACE.md` §4).
// A patch is followed on the surface: over the UV seams, never over the gap between two islands.

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "mesh/mask_image.h"
#include "surface/surface.h"
#include "uzp_core/manifest/json.h"

namespace uzp::surface {

/// The colours of an ID map, by the names of its legend; `#rrggbb` where there is none.
struct Palette {
    std::vector<std::string> names;
    std::vector<std::array<std::uint8_t, 3>> colours;

    /// The colour called `name`, or written `#rrggbb`. Throws `SurfaceError` listing the names.
    [[nodiscard]] std::uint8_t Index(const std::string& name) const;
};

/// A box of the world and the colours that may take each other's place in it, by the labels of the high mesh.
struct RelabelBox {
    std::string name;
    std::array<Vec3, 2> box{};
    std::vector<std::uint8_t> colours;
};

struct IdMapInputs {
    const Surface& surface;
    std::int32_t material = 0;
    const mesh::ImageRgba16& map;
    Palette palette;
    double smallest_cm2 = 0.0;             ///< a patch below this area is small
    std::vector<std::uint8_t> fill;        ///< the colours whose small patches go, each to the one of these round it
    double smooth_cm = 0.0;                ///< how wide the borders are smoothed; 0: not at all
    std::vector<RelabelBox> boxes;
    const Shell* high = nullptr;           ///< of the labels
    std::vector<std::int32_t> labels;      ///< per triangle of `high`, the colour's place in the legend
};

struct IdMapResult {
    std::optional<std::string> repaired;   ///< PNG, when a repair was asked for
    std::string patches;                   ///< PNG: the map given, dimmed, with a frame round each small patch
    core::json::Object report;
};
IdMapResult RepairIdMap(const IdMapInputs& inputs);

/// The palette of a legend (`id-legend-v1`).
Palette ReadLegend(const std::filesystem::path& legend);

/// The palette of a legend, or without one of the colours the map shows on the mesh.
Palette ReadPalette(const std::optional<std::filesystem::path>& legend, const mesh::ImageRgba16& map, const Texels& texels);

/// `{"boxes": [{"name", "box": [x0, x1, y0, y1, z0, z1], "colours": [...]}]}`, in metres with Z up and the front at -Y.
std::vector<RelabelBox> ReadBoxes(const std::filesystem::path& file, const Palette& palette);

/// A list of whole numbers in a NumPy file (`.npy`).
std::vector<std::int32_t> ReadLabels(const std::filesystem::path& file);

}  // namespace uzp::surface
