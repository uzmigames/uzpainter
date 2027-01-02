#pragma once

// Where a picture stands on a surface: what `marks.h` and `stamps.h` share.

#include <cstdint>
#include <vector>

#include "surface/nearest.h"
#include "surface/surface.h"

namespace uzp::surface {

/// The triangles of one material and who shares their points.
struct Skin {
    std::vector<std::int32_t> triangles;
    std::vector<Vec3> facing;                       ///< per triangle of the surface, out of it
    std::vector<std::vector<std::int32_t>> around;  ///< per point, the triangles of the material

    Skin(const Surface& surface, std::int32_t material);
    /// Finds the nearest of `triangles`.
    [[nodiscard]] NearestPoint Nearest(const Surface& surface) const;
};

/// The point of a picture's middle and the way it is turned.
struct Foot {
    std::size_t triangle = 0;
    Vec3 at{}, x{}, y{}, normal{};  ///< on the surface; the picture's right and up, and out of the surface
};

/// `at` brought to the surface, at most 10 mm; `up`: where the top of the picture points, then turned by `turn`
/// degrees counter-clockwise seen from outside. Throws `SurfaceError`.
Foot FootAt(const Surface& surface, const Skin& skin, const NearestPoint& nearest, Vec3 at, Vec3 up, double turn);

/// One side of the sheet in centimetres, for each of `triangles`: one number for all of an island that they touch,
/// or a relief would show its triangles.
std::vector<double> SheetSides(const Surface& surface, const std::vector<std::int32_t>& triangles);

}  // namespace uzp::surface
