#pragma once

// The files that lay the shared tiles on one set of maps (`DETAIL.md`, `docs/analysis/uz-material-format/07-format.md`).

#include <filesystem>

#include "uzp_core/manifest/json.h"

namespace uzp::detail {

struct DetailFiles {
    std::filesystem::path plan;
    std::filesystem::path out;
};
/// Writes the maps, the material, `<name>_surface.json` and the report, and returns the report. Nothing is written
/// unless everything was computed. Throws `surface::SurfaceError`, `uv::UvError` or `mesh::ImportError`.
core::json::Object MakeDetail(const DetailFiles& files);

}  // namespace uzp::detail
