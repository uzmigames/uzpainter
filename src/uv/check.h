#pragma once

// The measures of a mesh's UV (`UV.md` §6), taken from the corners as a file stores them: exact
// overlaps, flipped and empty triangles, islands and their distances, stretch and density.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "uv/piece.h"

namespace uzp::uv {

struct CheckInput {
    std::vector<Vec3> points;           ///< metres
    std::vector<Tri> triangles;
    std::vector<std::array<Vec2, 3>> uv;
    int sheet = 4096;
};

struct CheckResult {
    std::size_t triangles = 0, islands = 0;
    std::size_t overlapping_pairs = 0;  ///< pairs of triangles with a common area, neighbours included
    std::size_t flipped = 0, empty = 0, outside = 0;
    std::vector<std::array<std::int32_t, 2>> overlap_samples;  ///< at most 10
    double gap = 0.0;     ///< smallest distance between two islands, texels; the sheet for one island
    double border = 0.0;  ///< smallest distance to the edge of the sheet, texels
    std::array<double, 4> stretch{};  ///< p50, p90, p95, p99 by area
    double over_two = 0.0;            ///< share of the surface stretched more than twofold
    std::array<double, 3> density{};  ///< p10, p50, p90 by area, texels per centimetre
    double used = 0.0;                ///< share of the sheet
    std::vector<std::int32_t> island;  ///< per triangle
    std::vector<double> ratio;         ///< per triangle, its stretch
};

CheckResult Check(const CheckInput& input);

}  // namespace uzp::uv
