#pragma once

// The review of a paint (`src/review/REVIEW.md`), shared by `uzpainter_native.diagnostics.review_paint` and
// the worker's `paint_review`: what the exported maps hold in each region of the ID map, how much of
// each layer of the stack still shows under the ones above it, and a contact sheet of both. It reads
// the committed revision and changes nothing.

#include <filesystem>
#include <optional>
#include <vector>

#include "review/accepted.h"
#include "review/regions.h"
#include "uzp_core/manifest/json.h"
#include "uzp_core/types/ids.h"

namespace uzp::python {

struct ReviewRequest {
    core::Id texture_set = core::kNoId, stack = core::kNoId;
    std::filesystem::path out;                   ///< the folder of paint-review.json and paint-review.png
    std::optional<std::filesystem::path> maps;   ///< the folder of the exported maps
    std::optional<std::filesystem::path> id_map; ///< the set's ID mesh map without it
    std::vector<review::Region> names;           ///< the regions; each colour of the ID map without them
    std::optional<review::Accepted> accepted;    ///< the report and the sheet name what is outside; needs `maps`
    bool layers = true;                          ///< without them the regions and the maps alone, in seconds
};

/// `{"Plate": "#A02830", ...}`. `ValueError` for anything else.
std::vector<review::Region> RegionNames(const core::json::Value& names);

/// Writes the two files and returns the report. `ValueError` for a file or folder that is not there.
core::json::Object ReviewPaint(const ReviewRequest& request);

/// The maps of two folders that have the same file names, against each other: `{file: CompareMaps}`. A file
/// belongs to the texture set whose name it starts with, and its regions are those of the set's ID mesh map,
/// named by `names`; a set without one has a single region, `elsewhere`. `ValueError` when no name is in both.
core::json::Object CompareFolders(const std::filesystem::path& before, const std::filesystem::path& after,
                                  const std::vector<review::Region>& names);

}  // namespace uzp::python
