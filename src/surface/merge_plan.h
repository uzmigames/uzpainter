#pragma once

// The plan of a merged material, `uz/merge-plan/1` (`docs/analysis/merge-materials/README.md`), read and
// checked. What the plan says about its files is checked where they are read (`merge.cpp`).

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "uzp_core/manifest/json.h"

namespace uzp::surface {

/// The maps a merged material has, by the names of the plan.
enum class Role { base_color, normal, orm, emissive, dye_mask };
inline constexpr std::size_t kRoles = 5;
const char* NameOf(Role role);

struct PlanFile {
    std::filesystem::path path;
    std::string name;  ///< as the plan writes it
    std::string sha256;
};

struct PlanRange {
    std::size_t first = 0, count = 0;  ///< triangles
    std::size_t source = 0;
    std::string piece, region;
};
struct PlanLevel {
    PlanFile mesh;
    std::vector<PlanRange> ranges;  ///< in the order of their triangles, none left out and none twice
};

using PlanMaps = std::array<std::optional<PlanFile>, kRoles>;

struct PlanSource {
    std::string name, material;
    std::array<std::uint32_t, 2> size{};
    bool repeat = false;       ///< the sheet begins again beyond its edge
    bool bake_repeat = false;  ///< the caller accepts that a repeating texture is written out
    std::optional<std::array<double, 3>> base_color, emissive;
    std::optional<double> roughness, metallic;
    std::array<int, 3> orm{-1, -1, -1};  ///< the channel of its ORM map with occlusion, roughness, metallic
    PlanMaps maps;
};

/// The hues of a piece, as the game saves an outfit: a number for each channel of its mask, 0 as painted.
struct PlanHues {
    std::string piece;
    std::array<std::size_t, 4> numbers{};
};

struct PlanVariant {
    std::string name;
    std::vector<PlanMaps> maps;  ///< by source: the maps that differ
    std::vector<PlanHues> hues;
};

struct DyeArea {
    std::string piece, id;
    std::size_t source = 0;
    std::vector<std::string> parts;  ///< the regions it is on; empty: all of the piece
    PlanFile mask;
    std::size_t from = 0, to = 0;  ///< the channel in `mask`, and in the mask of the merged sheet
    std::optional<double> middle;  ///< the light in the middle of its paint; measured when it is not given
};

struct MergePlan {
    std::string name;
    std::uint32_t size = 0, far_size = 0;  ///< `far_size` 0: no far set
    std::size_t far_from_level = 0;        ///< the number of levels without a far set
    std::uint32_t gutter = 0;
    std::string allow_8192;
    bool green_down_in = false, green_down_out = false;
    std::string uv_new, uv_old;
    std::vector<PlanLevel> levels;
    std::vector<PlanSource> sources;
    std::vector<PlanVariant> variants;
    bool dye_in_mask = false;
    std::optional<PlanFile> hue_strips;  ///< the colours that the numbers of the hues mean
    std::vector<DyeArea> dye_areas;
    core::json::Array left_out;
};

/// `folder`: what the paths of the plan are relative to. Throws `SurfaceError` with the place in the plan.
MergePlan ReadMergePlan(std::string_view text, const std::filesystem::path& folder);

}  // namespace uzp::surface
