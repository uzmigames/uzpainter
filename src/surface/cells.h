#pragma once

// The borders between irregular cells that cover a surface, as cracks in a hide or the net of small vessels
// under a skin (`SURFACE.md` §2). A cell is what lies nearest to its own place on the surface (Voronoi), in
// space and not in the UV, so the net has no seams.

#include <array>
#include <cstdint>
#include <vector>

#include "surface/grain.h"
#include "surface/scatter.h"
#include "surface/surface.h"

namespace uzp::surface {

struct Net {
    std::array<double, 3> cell{};  ///< the mean size of a cell along the axes of the file's scene, in centimetres
    double open = 0.0;             ///< the share of the borders that is left out; what stays thins out towards it
    double bend = 0.3;             ///< how far the borders wander, as a share of the cell
    std::int64_t seed = 0;

    auto operator<=>(const Net&) const = default;
};

class CellNet {
public:
    /// Over the triangles of `material`. Throws `SurfaceError` for more cells than it takes.
    CellNet(const Surface& surface, std::int32_t material, const Net& net);

    /// How far `p` is from the nearest border over the surface, which faces `normal` there, in centimetres; more
    /// where a border thins out, and infinite when over `within`.
    [[nodiscard]] double ToBorder(Vec3 p, Vec3 normal, double within) const;
    [[nodiscard]] std::size_t Count() const { return m_places.size(); }

private:
    [[nodiscard]] Vec3 Scaled(Vec3 p) const { return {p.x / m_net.cell[0], p.y / m_net.cell[1], p.z / m_net.cell[2]}; }
    /// Where the net is asked instead of at `p`, so that its borders wander.
    [[nodiscard]] Vec3 Bent(Vec3 p) const;

    Net m_net;
    std::array<Grain, 3> m_bend{};
    Grain m_gaps;
    Spread m_rank;
    std::vector<Vec3> m_places;  ///< in cells, not centimetres
    Buckets m_grid{1.0};
};

}  // namespace uzp::surface
