#pragma once

// A tree of veins over a surface (`SURFACE.md` §2). Every point of the surface has its cheapest way to a trunk,
// where noise makes some ground dearer; the ways of points spaced evenly, joined, are the tree. A vein is as thick
// as what flows through it asks (Murray 1926).

#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "surface/scatter.h"
#include "surface/surface.h"

namespace uzp::surface {

struct Tree {
    double spacing = 0.0;             ///< between the ends of the veins, in centimetres
    double least = 0.0, most = 0.0;   ///< how thick a vein is, in centimetres
    double thin = 1.0;                ///< how high the mask is on the thinnest vein; 1 on the thickest
    std::vector<std::string> from;    ///< where the trunks start: names, colours; empty: anywhere
    std::vector<std::array<double, 3>> points;  ///< or at these places, in centimetres
    std::optional<double> trunks;     ///< between two trunks, in centimetres; 4 spacings without it
    std::int64_t seed = 0;

    auto operator<=>(const Tree&) const = default;
};

/// What a triangle of the mesh is at a place of its UV.
enum Ground : unsigned char { kPainted = 1, kTrunks = 2 };
using GroundAt = std::function<unsigned char(std::size_t triangle, mesh::Float2 uv)>;

class Veins {
public:
    /// Grows over the triangles marked in `grow` where `ground` gives something; the ends are where it gives
    /// `kPainted`. Throws `SurfaceError`, its text without the mask's name.
    Veins(const Surface& surface, const Tree& tree, const std::vector<char>& grow, const GroundAt& ground);

    /// A stretch of a vein.
    struct Stretch {
        Vec3 a, b;
        Vec3 normal;                ///< of the surface it lies on
        double at_a = 0.0, at_b = 0.0;  ///< half its thickness
    };
    std::vector<Stretch> stretches;
    std::size_t trunks = 0, ends = 0;
    double length = 0.0;            ///< of all veins, in centimetres
    double reached = 0.0;           ///< the share of the painted points that have a way to a trunk
};

/// The veins near a point.
class VeinsWithin {
public:
    /// `radii`: how far from its middle a vein counts, in halves of its thickness.
    VeinsWithin(const Veins& veins, double radii);

    struct Hit {
        double radii = std::numeric_limits<double>::infinity();  ///< from the middle of the nearest vein
        double half = 0.0;                                       ///< half its thickness there
    };
    /// Of the veins on the side of the surface that `normal` faces.
    [[nodiscard]] Hit Find(Vec3 p, Vec3 normal) const;

private:
    const Veins& m_veins;
    double m_radii;
    Buckets m_grid;
};

}  // namespace uzp::surface
