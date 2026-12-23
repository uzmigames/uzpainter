#pragma once

// Which connected piece of a mesh is which of another version of it. An eyeball is a hair above its
// socket, and that of a simpler mesh is flatter: nearer to the painted socket than to the painted eyeball.

#include <cstdint>
#include <vector>

#include "surface/nearest.h"
#include "surface/surface.h"

namespace uzp::surface {

/// The triangles of a material and the connected pieces they make.
struct Pieces {
    std::vector<std::int32_t> triangles;  ///< of the surface, in order
    std::vector<Vec3> facing;             ///< per triangle of the list, the way it faces, not unit
    std::vector<std::int32_t> piece;      ///< per triangle of the list
    std::int32_t count = 0;
    NearestPoint nearest;  ///< over the list

    Pieces(const Surface& surface, std::int32_t material);
};

/// Per piece of `a`, the piece of `b` in its place with its shape, -1 for none. Each piece is in one
/// pair at most; those nearest to each other are paired first, by the mean distance between them.
std::vector<std::int32_t> Pair(const Surface& a, const Pieces& of_a, const Surface& b, const Pieces& of_b);

}  // namespace uzp::surface
