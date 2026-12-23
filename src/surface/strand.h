#pragma once

// A connected piece of a part measured along its surface: how far each point is from the piece's
// root, how far from its tip, and a frame that follows it, for masks that run along a horn, a claw
// or a plate whatever way it bends.

#include <array>
#include <cstdint>
#include <vector>

#include "surface/surface.h"

namespace uzp::surface {

/// The shortest way over a triangle mesh from the nearest of `sources` to every point: fast marching
/// (Kimmel and Sethian, Computing geodesic paths on manifolds, 1998), with the edges where a
/// triangle gives no way. Infinite for a point no way reaches.
std::vector<double> SurfaceDistance(const std::vector<Vec3>& points, const std::vector<Tri>& triangles,
                                    const std::vector<std::int32_t>& sources);

class Strand {
public:
    /// `piece`: the triangles, connected; `roots`: its points at the root. A point is a tip when it
    /// is farther from the root than its neighbours, at least 0.55 of the way of the farthest, and
    /// 0.38 of that way from every other tip: a forked horn has two.
    Strand(const Surface& surface, const std::vector<std::int32_t>& piece, const std::vector<std::int32_t>& roots);

    struct Place {
        double from_root = 0.0;  ///< centimetres over the surface
        double to_tip = 0.0;     ///< to the nearest tip
    };
    /// At `weights` of the piece's triangle `index`.
    [[nodiscard]] Place At(std::size_t index, std::array<double, 3> weights) const;
    /// `point`, `from_root` along the piece, as {across, across, along} in centimetres: across, its
    /// distance from the piece's centre line on two axes that turn with it as little as they can.
    [[nodiscard]] Vec3 Unrolled(Vec3 point, double from_root) const;
    [[nodiscard]] double Extent() const { return m_length; }  ///< root to the farthest point
    [[nodiscard]] std::size_t Tips() const { return m_tips; }

private:
    static constexpr std::size_t kSteps = 32;
    std::vector<Tri> m_triangles;  ///< refined: triangle t became [t 4^levels, (t + 1) 4^levels)
    int m_levels = 0;
    std::vector<double> m_from_root, m_to_tip;
    double m_length = 0.0;
    std::size_t m_tips = 0;
    std::array<Vec3, kSteps + 1> m_centre{}, m_right{}, m_up{};
};

}  // namespace uzp::surface
