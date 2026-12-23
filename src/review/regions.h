#pragma once

// What the exported maps hold in each region of the ID map (`REVIEW.md` §2): its colour, value,
// saturation, roughness, metallic and glow, as numbers.

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "mesh/mask_image.h"
#include "uzp_core/manifest/json.h"

namespace uzp::review {

using Rgb = std::array<std::uint8_t, 3>;

struct Region {
    std::string name;  ///< `#RRGGBB` when nobody named it
    Rgb colour{};
    std::uint64_t texels = 0;
};

struct ReviewedMap {
    std::string name;  ///< the last word of the file's says what it holds: `T_Tick_ORM.png`
    mesh::ImageRgba16 image;
};

/// `#RRGGBB`.
Rgb ParseColour(std::string_view text);
std::string ColourName(Rgb colour);

/// The regions of an ID map: the colours `named`, or without them each colour of at least one texel
/// in 5,000 but black, the largest first. A colour within 30 codes of a region, over its three
/// channels, is of that region: an ID map that was filtered or saved has such edges.
std::vector<Region> RegionsOf(const mesh::ImageRgba16& id, std::vector<Region> named);

/// Per region, what each map says there. Maps whose last word is none of BaseColor, ORM,
/// Roughness, Metallic, Emissive and Opacity are left out.
core::json::Array MeasureRegions(const std::vector<Region>& regions, const mesh::ImageRgba16& id, const std::vector<ReviewedMap>& maps);

}  // namespace uzp::review
