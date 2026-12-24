#pragma once

// Paint plans (`src/python/PAINT.md`): the whole paint of a texture set in one JSON file, the mesh,
// the baked maps, the regions by the colour of the ID map and their layers and masks. `UzPainter.exe
// paint` makes the project from it, or repaints regions of the project it made, and exports the maps.
//
// The plan and every file it needs are read and checked before anything changes, with every problem
// in one message; painting is one transaction.

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "uzp_core/manifest/json.h"
#include "uzp_core/types/enums.h"

namespace uzp::python {

inline constexpr const char* kPaintPlanSchema = "uzpainter/paint/1";

struct PaintRequest {
    std::filesystem::path plan;
    /// Made when absent, else repainted.
    std::filesystem::path project;
    /// The regions and glows to paint; all of the plan's when empty. The files of the others are not read.
    std::vector<std::string> only;
    /// Where the maps are exported; none: no export.
    std::optional<std::filesystem::path> maps;
    /// The side of the maps in texels; the plan's `size` when absent.
    std::optional<int> size;
    /// The format of the exported Normal map; the plan's when absent.
    std::optional<core::NormalMapFormat> normal;
};

/// Paints (see above); no project may be open. Returns {schema, project, created, painted [names],
/// layers, kept [root layers of the project the plan does not name], maps?: {folder, generation, size,
/// files}, changed?: {file: `review::CompareMaps`} against the newest maps of that size and normal format that were in
/// the folder, apart?: `ExportLayerMaps` of what the plan paints apart}. `ValueError` for a plan that is malformed, names a missing file or does not fit the project.
core::json::Object Paint(const PaintRequest& request);

/// Exports the maps of `PAINT.md` §4 of the texture sets `sets` of the saved project `project` in `folder`.
/// Returns {folder, generation, size, files}.
core::json::Object ExportGameMaps(const std::filesystem::path& project, const std::vector<std::string>& sets, bool opengl,
                                  const std::filesystem::path& folder, int size);

/// Whether `side` is a power of two from 128 to 8192.
bool IsSide(int side);

}  // namespace uzp::python
