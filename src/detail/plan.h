#pragma once

// The plan `uz/detail-plan/1` and the library of tiles `uz/detail-library/1`, read and checked (`DETAIL.md` has the
// tables of their names).

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "detail/plan_reader.h"

namespace uzp::detail {

struct Strength {
    double tone = 0.0, relief = 0.0, roughness = 0.0;
};

/// A tile of the library, with the strengths the plan gives it.
struct Tile {
    std::string name;
    PlanFile file;
    double size_mm = 0.0;      ///< of the whole tile
    bool directional = false;  ///< it is turned to the long way of the part it lies on
    Strength strength;
};

struct Region {
    std::string name;
    std::array<std::uint8_t, 3> colour{};  ///< on the ID map
    std::optional<std::size_t> tile;       ///< in `Plan::tiles`; none: the base alone
    double amount = 1.0;
    bool flesh = false;  ///< light goes through it where it is thin
};

struct Plan {
    std::string name;  ///< begins the names of the files
    PlanFile mesh;
    std::optional<std::string> material;  ///< the set of the mesh; needed when it has several
    std::optional<double> unit_cm;
    PlanFile albedo, normal, orm;
    std::optional<PlanFile> emissive, height;
    double height_cm = 0.0;  ///< from the white of `height` down to its black
    bool green_down = false;
    PlanFile id_map, library;
    std::vector<Tile> tiles;  ///< all of the library
    std::vector<Region> regions;
    std::optional<PlanFile> thickness;
    bool thin_is_white = false;
    std::string textures, tile_textures;  ///< folders of the engine's content, for the material
};

/// How far a texel of the ID map may be from the colour of its region, summed over the channels.
inline constexpr int kSameColour = 30;

/// `folder`: what the paths of the plan are relative to. The paths of the tiles are relative to their library.
/// Throws `surface::SurfaceError` with the place in the file.
Plan ReadPlan(std::string_view text, const std::filesystem::path& folder);

}  // namespace uzp::detail
