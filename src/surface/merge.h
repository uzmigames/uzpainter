#pragma once

// The maps of several materials on one sheet (`SURFACE.md` §4). UzToolbox joins the meshes and lays their
// islands out again; its plan (`merge_plan.h`) says which triangles came from which material. Each texel of
// the new sheet is found through the old UV of its own triangle, so nothing takes the paint of what lies near.

#include <filesystem>
#include <optional>
#include <string>

#include "uzp_core/manifest/json.h"

namespace uzp::surface {

struct MergeFiles {
    std::filesystem::path plan;
    std::filesystem::path out;           ///< the folder of the maps and `merge-report.json`; a variant's is in it, by its name
    std::optional<std::string> variant;  ///< writes the maps that differ in it, without it the whole set
};

/// Writes the set and returns its report. Nothing is written unless everything was computed. Throws
/// `SurfaceError`, `uv::UvError` or `mesh::ImportError`.
core::json::Object MergeMaps(const MergeFiles& files);

}  // namespace uzp::surface
