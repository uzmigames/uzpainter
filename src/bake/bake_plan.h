#pragma once

// Bake plans (`src/bake/BAKE.md`): the mesh maps of a texture set from one JSON file, in one bake. A texel
// that a short ray leaves without a hit takes the next longer one; with the regions of both meshes a longer
// ray counts only on the material its own face may show, and a sheet that hangs free in front of another
// piece is a miss of it (`ray_reach.h`). `UzPainter.exe bake` writes the maps and a report; no project.
//
// The rays and the maps are those of a production bake (`production_maps.h`).

#include <cstdint>
#include <filesystem>
#include <optional>

#include "render/backend.h"
#include "uzp_core/manifest/json.h"

namespace uzp::bake {

inline constexpr const char* kBakePlanSchema = "uzpainter/bake/1";

struct BakePlanRequest {
    std::filesystem::path plan;
    std::filesystem::path out;          ///< the folder of `<name>_<map>.png` and `<name>_bake.json`
    std::optional<std::uint32_t> size;  ///< the side of the maps; the plan's without it
    render::Backend backend = render::kDefaultBackend;  ///< with one that is not the system's own, the processor casts the rays
};

/// Bakes the plan and returns the report it writes. Nothing is written unless every map was made. Throws
/// `core::ValueError` with everything that is wrong with the plan, or the error of a file or of the bake.
core::json::Object BakeFromPlan(const BakePlanRequest& request);

}  // namespace uzp::bake
