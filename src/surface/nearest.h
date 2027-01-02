#pragma once

// The point of a set of triangles nearest to a point. A repeated corner makes a segment or a point,
// so edges and points are searched the same way.

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

#include "uv/piece.h"

namespace uzp::surface {

class NearestPoint {
public:
    struct Hit {
        std::int32_t triangle = -1;  ///< -1: none within the distance
        double distance = 0.0;
        std::array<double, 3> weights{};
    };

    explicit NearestPoint(std::vector<std::array<uv::Vec3, 3>> triangles);

    [[nodiscard]] bool Empty() const { return m_triangles.empty(); }
    /// The nearest point within `within`, of the triangles `accept` takes (all without it).
    [[nodiscard]] Hit Find(uv::Vec3 point, double within, const std::function<bool(std::int32_t)>& accept = {}) const;
    /// Shows `visit` every triangle within `within`, and some a little farther away.
    void Near(uv::Vec3 point, double within, const std::function<void(std::int32_t)>& visit) const;

private:
    struct Node {
        uv::Vec3 low, high;
        std::uint32_t first = 0;  ///< a leaf's first triangle of `m_order`; else its second child
        std::uint32_t count = 0;  ///< 0: an inner node, whose first child is the next node
    };
    void Build(std::uint32_t first, std::uint32_t count);

    std::vector<std::array<uv::Vec3, 3>> m_triangles;
    std::vector<std::int32_t> m_order;
    std::vector<Node> m_nodes;
};

}  // namespace uzp::surface
