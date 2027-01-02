#pragma once

// The material graph of UzEngine (`.uzmat`, version 1) that joins the maps of a set and its tiles.

#include <string>
#include <vector>

#include "detail/plan.h"
#include "uzp_core/manifest/json.h"

namespace uzp::detail {

struct LaidTile {
    const Tile* tile = nullptr;
    double repeats = 1.0;  ///< of the tile over the sheet
};

struct Material {
    std::string name;
    std::string textures, tile_textures;  ///< folders of the engine's content
    std::vector<LaidTile> tiles;          ///< by the channel of the weights
    bool turn = false, emissive = false, opacity = false, green_down = false;
    double height_cm = 0.0;  ///< the depth of its Height map; 0: it has none
};

core::json::Object GraphOf(const Material& material);

/// The file of a tile in the engine's content.
std::string TileTexture(const std::string& folder, const Tile& tile);

}  // namespace uzp::detail
