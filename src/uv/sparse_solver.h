#pragma once

// A direct solver for the unwrap's symmetric positive definite systems: 2 x 2 blocks, one per pair of
// vertices (an UV has two unknowns), factored as L Lᵀ row by row over the elimination tree. The order
// comes from a nested dissection of the vertices' positions, which suits a surface.

#include <array>
#include <cstdint>
#include <utility>
#include <vector>

#include "uv/piece.h"

namespace uzp::uv {

/// Row-major 2 x 2 block.
using Block = std::array<double, 4>;

/// The elimination order of a graph whose vertices lie at `points` (z = 0 for a plane).
/// `pairs` are its edges.
std::vector<std::int32_t> DissectionOrder(const std::vector<Vec3>& points,
                                          const std::vector<std::pair<std::int32_t, std::int32_t>>& pairs);

class BlockCholesky {
public:
    /// `pairs` are the distinct (i, j), i != j, with a block off the diagonal; `order` is the
    /// elimination order, a permutation of 0..n-1.
    void Analyze(std::size_t n, const std::vector<std::pair<std::int32_t, std::int32_t>>& pairs,
                 const std::vector<std::int32_t>& order);
    /// `diagonal[i]` is block (i, i) and `off[p]` block (i, j) of `pairs[p]` = (i, j); block (j, i) is
    /// its transpose. False when the matrix is not positive definite.
    bool Factor(const std::vector<Block>& diagonal, const std::vector<Block>& off);
    /// Replaces the right side `x` by the solution.
    void Solve(std::vector<Vec2>& x) const;

private:
    struct RowEntry {
        std::int32_t column;
        std::int32_t pair;
        bool transposed;
    };
    std::size_t n_ = 0;
    std::vector<std::int32_t> order_, inverse_, parent_;
    std::vector<std::size_t> row_begin_;
    std::vector<RowEntry> rows_;
    std::vector<std::size_t> column_begin_, column_end_;
    std::vector<std::int32_t> row_index_;
    std::vector<Block> values_;
    std::vector<Block> pivot_;  // lower triangle of each diagonal factor
};

}  // namespace uzp::uv
