#pragma once

// The angle of each UV island: where the long way of its part (a horn, a tooth) points on the sheet.

#include <cstdint>
#include <vector>

#include "detail/regions.h"
#include "export/png_writer.h"
#include "surface/surface.h"

namespace uzp::detail {

struct Turns {
    exporter::PngImage image;        ///< cosine and sine, `v * 2 - 1`; the third channel is empty
    std::vector<double> degrees;     ///< from 0 to 180, of the islands that show a tile with a direction
    std::size_t islands_unseen = 0;  ///< of those, the ones too small to have a texel of `image`
};

/// `turned`, per region: it shows a tile with a direction. The angle is 0 where the long way of the part points down on
/// the sheet, and grows as it turns to the right. An island without such a region has the angle 0.
Turns TurnIslands(const surface::Surface& surface, std::int32_t material, const RegionMap& map, const std::vector<bool>& turned, std::uint32_t side);

}  // namespace uzp::detail
