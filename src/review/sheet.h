#pragma once

// A contact sheet: small pictures in rows, each with its name under it (`REVIEW.md` §4).

#include <cstdint>
#include <string>
#include <vector>

#include "mesh/mask_image.h"

namespace uzp::review {

struct Tile {
    std::string label;  ///< UTF-8; cut with an ellipsis where it is wider than the picture
    std::uint32_t width = 0, height = 0;
    std::vector<std::uint8_t> rgb;
};

/// The longest side of a picture of the sheet.
inline constexpr std::uint32_t kTileSide = 256;

/// `image` at most `kTileSide` on a side, each texel the mean of those it covers.
Tile TileOf(std::string label, const mesh::ImageRgba16& image);

/// The PNG of the sheet, eight pictures in a row.
std::string SheetPng(const std::vector<Tile>& tiles);

}  // namespace uzp::review
