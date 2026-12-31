#pragma once

// The mesh maps of a production project (`BakeRequest::production`: `uzp-production-1`, decisions 433
// and 434), baked by UzPainter's own rules where no recording says what the reference program's
// bakers do. The exact profiles never reach this file: they keep the refusals of
// `position_baker.h`, `world_normal_baker.h`, `thickness_baker.h` and `embree_baker.cpp`.
//
// The conventions are those UzPainter's masks and generators read (`src/procedural/generators.h`),
// and the rules follow UzmiGames' own Toolbox operation `bake.maps`. Codes are
// round(65535 clamp(v, 0, 1)):
//
// - Position (RGB16): each axis of the high point over the box of `NormalizationScale` ("Full
//   Scene": the project mesh; "Per Material": the texture set's low parts), 0 at its lower and 1 at
//   its upper face; an axis without extent is 0.5. BSphere: the sphere around that box, one scale
//   for the three axes. One axis: that axis's value in the three channels. None is refused: a
//   distance in centimetres has no 16-bit code.
// - WorldSpaceNormal (RGB16): 0.5 n + 0.5 of the interpolated high normal, scene axes.
// - Curvature (L16): `NbSecondary` probes at equal angles on the circle of `SamplingRadius` r around
//   the hit, each cast along the inward normal from 2 r above the tangent plane to 2 r below it,
//   first front face; s the signed height of what it meets over the plane. Probes that meet nothing
//   are left out. k r = -2 mean(s) / r is the mean curvature times the radius: above 0 where convex.
//   The value is 0.5 + 0.5 clamp(k r / b, -1, 1), so 0.5 is flat; b is the bound of
//   `TonemappingBounds` (-b, b), or with `AutoMinMax` the 99th percentile of |k r| over the hits, at
//   least 0.05.
// - Thickness (L16): `NbSecondary` rays inside the cone of full angle `Spread` around the inward
//   normal, first hit of either side, the hit triangle skipped; a ray that meets nothing counts
//   `MaxDistance`. The value is the mean of distance / `MaxDistance` ("Relative to ray distances"),
//   or that mean stretched from the bake's lowest to its highest ("Relative to min/max"): thick is
//   bright. None is refused, as for Position. The rays are reduced texel by texel; none is stored.
// - `SubSampling`: a texel is the mean of its hit sub-samples, renormalised for the two normals.
// - Misses: a sampled texel none of whose rays hit holds a neutral value, never a neighbour's:
//   Normal flat, AO 1, WorldSpaceNormal and Position the low surface's own, Curvature 0.5, Thickness
//   0; ID stays black, which no region has. They are counted (`BakeResult::fallback_texels`,
//   `fidelity_evidence` `contains_fallback`) and `MissImage` shows them.
// - `DilationWidth` extends every map (`dilation.h`), the two normals as unit vectors.

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include "bake/bake_request.h"
#include "bake/dilation.h"
#include "bake/ray_caster.h"
#include "bake/sampling.h"
#include "uzp_core/manifest/json.h"

namespace uzp::bake {

/// Refuses what the rules above do not cover, before any work (`NotYetSupported`, `ValueError`).
void ValidateProduction(const BakeRequest& request);

/// Allocates the maps of `request` and records the effective radius, distances and box.
void PrepareProduction(const BakeRequest& request, BakeResult& result);

/// Casts one ray from `origin` along the unit `direction` over [tnear, tfar]: the distance of its
/// first hit, or nothing.
using RayFunction =
    std::function<std::optional<float>(const Vec3d& origin, const Vec3d& direction, float tnear, float tfar)>;

/// What the sub-samples of one texel sum to.
struct ProductionTexel {
    Vec3d low_point, low_normal;              ///< over the covered sub-samples
    Vec3d point, normal, tangent_normal;      ///< over the hit sub-samples, as the next two
    double curvature = 0.0;                   ///< k r
    double thickness = 0.0;                   ///< mean distance / maximum
};

/// Casts the Curvature and Thickness rays of sub-sample `sub` of texel `texel` from its high point (mesh
/// units) with its unit normal. `front` meets front faces only (Curvature), `wall` both sides but the
/// hit triangle (Thickness).
void AddProductionRays(const BakeResult& result, ProductionTexel& sum, std::size_t texel, std::uint32_t sub,
                       const Vec3d& point, const Vec3d& normal, const RayFunction& front, const RayFunction& wall);

/// The same rays for a `RayCaster`, and what it summed of them.
void SetProductionRays(const BakeResult& result, RayRules& rules);
void AddProductionSums(const BakeResult& result, ProductionTexel& sum, const RaySums& rays);

/// Writes a texel of `covered` sub-samples, `hits` of them hit; with none its neutral value.
void WriteProductionTexel(BakeResult& result, std::size_t texel, const ProductionTexel& sum, std::uint32_t covered,
                          std::uint32_t hits);

/// After every texel is cast: the automatic bounds, the codes of Curvature and Thickness, the neutral
/// values of the misses and the dilation of every map by `plan`.
void FinishProduction(const BakeRequest& request, const DilationPlan& plan, BakeResult& result);

/// What a binding of `usage` records as its `effective_normalization`: the settings by the
/// reference program's labels and the box, radius, distances and bounds applied. Empty for Normal,
/// AO and ID.
core::json::Object ProductionNormalizationJson(const BakeResult& result, MeshMapUsage usage);

/// What of `usage` is UzPainter's own rule, for the receipt's `uncertified` list.
std::string ProductionRule(MeshMapUsage usage);

}  // namespace uzp::bake
