#pragma once

// Painted maps moved to a mesh with other UVs (`SURFACE.md` §3). Each texel of the target takes what
// the source shows at the nearest point of its surface that faces the same way, in the same piece
// where both meshes have it (`pairs.h`). The two meshes are in the same place: a level of detail of the same creature, or the same mesh unwrapped again.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "mesh/mask_image.h"
#include "surface/surface.h"
#include "uzp_core/manifest/json.h"

namespace uzp::surface {

/// `colour` is averaged as light (its samples are sRGB), `data` as it is, `normal` is turned from the
/// tangent frame of the source to that of the target.
enum class MapKind { data, colour, normal };

/// By the last word of a map's name: `BaseColor` or `Emissive` and their synonyms, `Normal`.
MapKind KindOf(std::string_view stem);

struct SourceMap {
    std::string name;  ///< the file's, `T_Tick_Normal.png`
    MapKind kind = MapKind::data;
    mesh::ImageRgba16 image;
};

struct TransferInputs {
    const Surface& from;
    const Surface& to;
    std::int32_t from_material = 0, to_material = 0;
    std::uint32_t size = 4096;
    std::uint32_t padding = 16;
    double within_cm = 1.0;  ///< a texel with no source as near as this takes its neighbour's colour
    bool directx = false;    ///< the normal maps' green points down the sheet
};

struct TransferResult {
    std::vector<std::string> pngs;  ///< of the maps, in their order
    core::json::Object report;
};

TransferResult Transfer(const TransferInputs& inputs, const std::vector<SourceMap>& maps);

}  // namespace uzp::surface
