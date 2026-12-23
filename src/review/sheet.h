#pragma once

// A contact sheet: small pictures in rows, each with its name under it (`REVIEW.md` §6).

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

/// The region `region` of `labels` (`LabelsOf` at the size of `image`) alone on the paper: each texel the mean of
/// those of the region it covers, so that a thin one is seen too.
Tile TileOfRegion(std::string label, const mesh::ImageRgba16& image, const std::vector<std::int16_t>& labels, std::int16_t region);

/// The PNG of the sheet, eight pictures in a row.
std::string SheetPng(const std::vector<Tile>& tiles);

}  // namespace uzp::review
