#pragma once

// Root layers exported apart (`src/python/PAINT.md` §8): a scar, a tattoo or dirt as files of its own to lay over a plain
// base. A layer or group is evaluated alone, shown or not, before it meets the base, so its colour is its own and not
// mixed with what is under it, and its alpha is how much it covers.

#include <filesystem>
#include <string>
#include <vector>

#include "uzp_core/manifest/json.h"
#include "uzp_core/types/enums.h"
#include "uzp_core/types/ids.h"

namespace uzp::python {

struct LayerMapsRequest {
    core::Id texture_set = core::kNoId;
    core::Id stack = core::kNoId;
    std::vector<std::string> layers;  ///< names of root layers
    core::NormalMapFormat normal = core::NormalMapFormat::OpenGL;
    std::filesystem::path folder;
    int size = 0;  ///< the side of the maps
};

/// Writes `<texture set>_<layer>_<map>.png`, 8-bit RGBA, for what each layer paints of BaseColor, Roughness, Metallic,
/// Emissive, Opacity and Normal, from the open project. Returns per layer {layer, files, blend: [{layer, channel, mode}
/// of what mixes with what is under it]}. `ValueError` for a name that is no root layer or is that of two, and for a
/// layer that paints nothing; nothing is written then.
core::json::Array ExportLayerMaps(const LayerMapsRequest& request);

}  // namespace uzp::python
