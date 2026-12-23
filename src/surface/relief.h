#pragma once

// The high-detail mesh a low was made from (`SURFACE.md` §2): how far its surface stands out of itself
// smoothed, and which way its folds run, for masks of furrows, ridges and what lies along them.

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include "surface/nearest.h"
#include "surface/surface.h"

namespace uzp::surface {

class High {
public:
    explicit High(Shell shell);
    ~High();

    struct Place {
        std::int32_t triangle = 0;
        std::array<float, 3> weights{};
    };
    /// The nearest point of the surface that faces the way of `normal`; the nearest of all when none does.
    [[nodiscard]] Place Under(Vec3 point, Vec3 normal) const;

    /// Per point, how many centimetres it stands out of the surface smoothed over `size` centimetres: above zero
    /// on a ridge, below in a furrow. The smoothing is one step of diffusion with the variance of a Gaussian of
    /// that size; it is measured in space, so the density of the triangles does not change it.
    const std::vector<float>& Relief(double size);
    [[nodiscard]] double At(const std::vector<float>& values, const Place& place) const;

    /// Which way the folds of `size` run at a place, over the surface facing `normal`: a unit vector, and how
    /// clearly, from 0 (none, or every way) to 1.
    struct Way {
        Vec3 along;
        double clear = 0.0;
    };
    /// Computed once per size, before the first `WayAt` of it.
    void FindFolds(double size);
    [[nodiscard]] Way WayAt(double size, const Place& place, Vec3 normal) const;

private:
    struct Graph;
    /// The rises and falls of the relief around a point: xx, yy, zz, xy, xz, yz of its slope times itself.
    using Slopes = std::array<float, 6>;

    Shell m_shell;
    std::unique_ptr<const Graph> m_graph;
    std::unique_ptr<const NearestPoint> m_nearest;
    std::map<double, std::vector<float>> m_relief;
    std::map<double, std::vector<Slopes>> m_folds;
};

}  // namespace uzp::surface
