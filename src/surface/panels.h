#pragma once

// A surface laid flat for a pattern that repeats (`pattern.h`), as the panels of a garment.
//
// The islands of the sheet's UV are flat shapes already, cut where few look and little stretched, so each of them is a
// panel: as long and as wide as the surface is, seen from outside, with one way of the model upwards. Two that were cut apart
// are sewn together again where their edges fit, and the pattern goes on there without a break. Where they do not fit,
// as where a cloth is taken in, it breaks as it does at the seam of a real garment, by as little as their edges allow.

#include <array>
#include <cstdint>
#include <vector>

#include "surface/surface.h"

namespace uzp::surface {

struct Panels {
    std::vector<std::array<uv::Vec2, 3>> flat;  ///< per triangle of the surface: its corners in the plane, centimetres
    std::vector<std::array<uv::Vec2, 3>> curve; ///< per triangle: what its edges bend by there (`relax.h`)
    std::vector<std::int32_t> part;             ///< per triangle: what is sewn together has one number; -1: not asked for
    std::vector<double> side;                   ///< per triangle: one side of the sheet there, centimetres
    std::size_t parts = 0;
    double stretch = 1.0;                       ///< the longer way over the shorter one: 90 % of the area has less
    double seams_cm = 0.0;                      ///< of the cuts where a pattern breaks
};

/// Lays `triangles` flat; `up` points up in the plane, as the mean over each panel. What is smaller than `even_cm`
/// evens out.
Panels LayFlat(const Surface& surface, const std::vector<std::int32_t>& triangles, Vec3 up, double even_cm);

}  // namespace uzp::surface
