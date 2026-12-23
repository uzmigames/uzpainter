#pragma once

// The fine detail of the exported maps in each region of the ID map (`REVIEW.md` §3): how strong the
// changes of the lightness, the roughness and the relief are, in bands from the finest to the broadest.

#include <optional>
#include <string>
#include <vector>

#include "mesh/mask_image.h"
#include "mesh/texturing_mesh.h"
#include "review/regions.h"
#include "uzp_core/manifest/json.h"

namespace uzp::review {

/// The centimetres on the surface that one unit of the UV square covers, the square root of area over area:
/// of a material's whole texture set, and of each region. 0 where no triangle has its middle.
struct SurfaceScale {
    double set = 0.0;
    std::vector<double> regions;
};
SurfaceScale SurfaceScaleOf(const mesh::TexturingMesh& mesh, const std::string& material, const std::vector<Region>& regions,
                            const mesh::ImageRgba16& id);

/// Adds `detail` to each region of `measured` (`MeasureRegions`) from the maps named BaseColor, ORM or
/// Roughness, and Normal; with `scale` also `texel_cm` and the bands in centimetres.
void MeasureDetail(const std::vector<Region>& regions, const mesh::ImageRgba16& id, const std::vector<ReviewedMap>& maps,
                   const std::optional<SurfaceScale>& scale, core::json::Array& measured);

}  // namespace uzp::review
