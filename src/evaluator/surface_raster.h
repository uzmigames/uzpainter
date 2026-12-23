#pragma once

// The surface of a texture set texel by texel, for the production sources that follow the mesh
// (production_sources.h: triplanar projections, masks computed from mesh maps): which triangle
// covers each texel centre (geometry_mask.h `CoveredTexels`, the coverage every geometry mask
// uses) and, from it, the position and the interpolated vertex normal there. Positions are given in
// the mesh's own frame: the bounding box of every object of the mesh, in the file's scene space
// turned Y up, moved to the origin and divided by its longest side, so a coordinate runs over at
// most [-1/2, 1/2] whatever the file's unit.
//
// A texel no triangle covers takes the nearest covered one: its triangle's plane continued up to
// `kSurfaceReach` texels, so a relief keeps its slope across an island's border, and the nearest
// covered texel's own point beyond.

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace uzp::mesh {
struct TexturingMesh;
}

namespace uzp::evaluator {

inline constexpr float kSurfaceReach = 4.0f;

/// The longest side of the mesh's bounding box, in file units: what one tile of a triplanar
/// projection of scale 1 covers.
[[nodiscard]] double LongestSide(const mesh::TexturingMesh& mesh);

struct SurfacePoint {
    std::array<float, 3> position{};
    std::array<float, 3> normal{};  ///< unit length
    /// The change of `position` from one texel to the next along a row and down a column.
    std::array<float, 3> perColumn{};
    std::array<float, 3> perRow{};
};

class SurfaceRaster {
public:
    [[nodiscard]] uint32_t Width() const { return m_width; }
    [[nodiscard]] uint32_t Height() const { return m_height; }
    /// No triangle of the material covers any texel.
    [[nodiscard]] bool Empty() const { return m_facets.empty(); }
    [[nodiscard]] bool Covered(uint32_t x, uint32_t y) const { return (m_owner[Index(x, y)] & kNearest) == 0; }
    /// The covered texel (row width + column) nearest to (x, y): itself when it is covered.
    [[nodiscard]] uint32_t NearestCovered(uint32_t x, uint32_t y) const {
        const uint32_t owner = m_owner[Index(x, y)];
        return (owner & kNearest) != 0 ? owner & ~kNearest : static_cast<uint32_t>(Index(x, y));
    }
    [[nodiscard]] SurfacePoint At(uint32_t x, uint32_t y) const;

    /// The surface of the triangles of `material` over a `width` x `height` set. Empty when the mesh lacks
    /// the material.
    static std::shared_ptr<const SurfaceRaster> Rasterize(const mesh::TexturingMesh& mesh, const std::string& material,
                                                          uint32_t width, uint32_t height);

private:
    static constexpr uint32_t kNearest = 0x80000000u;

    /// The affine map from texel space to the surface, from the triangle's first corner.
    struct Facet {
        std::array<float, 2> origin{};
        std::array<float, 3> position{};
        std::array<float, 3> normal{};
        std::array<float, 3> positionPerColumn{};
        std::array<float, 3> positionPerRow{};
        std::array<float, 3> normalPerColumn{};
        std::array<float, 3> normalPerRow{};
        /// Its texels are far larger than the set's typical one: never continued past its border.
        bool stretched = false;
    };

    [[nodiscard]] size_t Index(uint32_t x, uint32_t y) const { return size_t{y} * m_width + x; }
    void FillUncovered();

    uint32_t m_width = 0;
    uint32_t m_height = 0;
    std::vector<Facet> m_facets;
    /// Per texel: its facet, or `kNearest` with the nearest covered texel.
    std::vector<uint32_t> m_owner;
};

}  // namespace uzp::evaluator
