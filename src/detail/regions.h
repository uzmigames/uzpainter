#pragma once

// Which region of the plan each texel of the ID map is in, and what follows from it: the weights of the tiles and
// the share of flesh.

#include <cstdint>
#include <vector>

#include "detail/plan.h"
#include "export/png_writer.h"
#include "mesh/mask_image.h"
#include "surface/surface.h"

namespace uzp::detail {

struct RegionMap {
    std::uint32_t size = 0;
    std::vector<std::int16_t> region;  ///< per texel, rows top first; -1: far from the islands
    std::vector<double> area_cm2;      ///< per region, on the mesh

    [[nodiscard]] std::int16_t At(double u, double v) const;
    /// The mean, over a texel of a sheet of `side`, of the `value` of each region.
    [[nodiscard]] double Mean(const std::vector<double>& value, std::uint32_t side, std::uint32_t column, std::uint32_t row) const;
};

/// A texel takes the region with its colour, or that of the nearest texel that has one. Throws
/// `surface::SurfaceError` when the mesh shows a colour of no region.
RegionMap MapRegions(const Plan& plan, const mesh::ImageRgba16& id, const surface::Surface& surface, std::int32_t material);

/// The weights of up to four tiles, one in each channel. They add up to at most 255 in every texel.
exporter::PngImage Weights(const Plan& plan, const RegionMap& map, const std::vector<std::size_t>& tiles, std::uint32_t side);

}  // namespace uzp::detail
