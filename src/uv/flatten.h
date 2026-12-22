#pragma once

// The flat shape of an opened piece (`UV.md` §3): a convex start (Tutte 1963; Floater 1997), then
// Newton steps on the symmetric Dirichlet energy (Smith and Schaefer 2015) with its Hessian made
// positive definite mode by mode (Smith, De Goes and Kim 2019). Every step stops before a triangle
// turns over. When the border of the result crosses itself, the piece is flattened again with a
// barrier on the border and steps that stop before it meets itself: no flipped face, no overlap.

#include <cstddef>
#include <vector>

#include "uv/piece.h"

namespace uzp::uv {

struct FlattenOptions {
    int iterations = 300;
    /// Stops when the energy falls by less than this fraction in a step.
    double settle = 1e-5;
};

/// Per triangle, the stretch of the flat shape: the larger and the smaller singular value.
struct Stretch {
    double major = 1.0;
    double minor = 1.0;
};

struct Flat {
    Piece piece;              ///< the opened piece without the fans that closed its holes
    std::vector<Vec2> uv;     ///< per point of `piece`, in the units of the piece
    std::vector<Stretch> stretch;
    double p90 = 0.0;         ///< of major / minor, by area
    double energy = 0.0;      ///< mean by area; 4 for an isometry
    int iterations = 0;
    bool guarded = false;     ///< the border had to be kept from meeting itself
};

/// Flattens `opened`, a disk whose first `real` triangles are the piece's own. Throws `UvError` when
/// it is not a disk or the start fails.
Flat Flatten(const Piece& opened, std::size_t real, const FlattenOptions& options = {});

/// The value that the fraction `at` of the weight lies below.
double WeightedQuantile(const std::vector<double>& values, const std::vector<double>& weights, double at);

}  // namespace uzp::uv
