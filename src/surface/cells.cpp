#include "surface/cells.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>

namespace uzp::surface {

namespace {

constexpr double kInfinity = std::numeric_limits<double>::infinity();
constexpr double kCube = 0.5;             ///< of a cell: one candidate place in each
constexpr double kApart = 1.0 / 1.2;      ///< places this far apart, and no closer, have cells of 1 on average
constexpr double kMostSamples = 40e6;
constexpr int kFarthest = 4;              ///< cubes searched around a point for its cell

Grain Gaps(const Net& net) {
    Grain out;
    for (std::size_t k = 0; k < 3; ++k) out.cell[k] = 1.5 * net.cell[k];
    out.octaves = 2;
    out.seed = net.seed + 2'000'003;
    return out;
}

}  // namespace

CellNet::CellNet(const Surface& surface, std::int32_t material, const Net& net) : m_net(net), m_gaps(Gaps(net)), m_rank(m_gaps) {
    for (std::size_t axis = 0; axis < 3; ++axis) {
        for (std::size_t k = 0; k < 3; ++k) m_bend[axis].cell[k] = 0.9 * net.cell[k];
        m_bend[axis].octaves = 2;
        m_bend[axis].seed = net.seed * 3 + static_cast<std::int64_t>(axis) + 1'000'003;
    }
    // In each cube of half a cell that the surface goes through, the sample of it nearest to a random point of the cube.
    struct Candidate {
        std::array<std::int64_t, 3> cube{};
        double away = kInfinity;
        Vec3 p;
    };
    std::vector<std::size_t> own;
    double samples = 0.0;
    const auto corners = [&](std::size_t t) {
        std::array<Vec3, 3> c = surface.Corners(t);
        for (Vec3& p : c) p = Scaled(p);
        return c;
    };
    const auto steps = [](const std::array<Vec3, 3>& c) {
        return std::max(1.0, std::ceil(std::max({Length(c[1] - c[0]), Length(c[2] - c[1]), Length(c[0] - c[2])}) / (0.5 * kCube)));
    };
    for (std::size_t t = 0; t < surface.triangles.size(); ++t) {
        if (surface.material[t] != material) continue;
        own.push_back(t);
        const double n = steps(corners(t));
        samples += 0.5 * n * n;
        if (samples > kMostSamples) throw SurfaceError("net.cm is too small for a surface of this size");
    }
    std::vector<std::vector<Candidate>> found(own.size());
    ForRanges(own.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t t = first; t < last; ++t) {
            const std::array<Vec3, 3> c = corners(own[t]);
            const int n = static_cast<int>(steps(c));
            for (int i = 0; i <= n; ++i) {
                for (int j = 0; i + j <= n; ++j) {
                    const Vec3 p = Blend(c, {static_cast<double>(n - i - j) / n, static_cast<double>(i) / n, static_cast<double>(j) / n});
                    const std::array<std::int64_t, 3> cube{static_cast<std::int64_t>(std::floor(p.x / kCube)), static_cast<std::int64_t>(std::floor(p.y / kCube)),
                                                           static_cast<std::int64_t>(std::floor(p.z / kCube))};
                    const auto chance = [&](std::uint64_t axis) {
                        return Random(net.seed, static_cast<std::uint64_t>(cube[0]) * 0x165667b19e3779f9u ^ static_cast<std::uint64_t>(cube[1]) << 21 ^ static_cast<std::uint64_t>(cube[2]) << 42, axis);
                    };
                    const Vec3 aim{(static_cast<double>(cube[0]) + chance(0)) * kCube, (static_cast<double>(cube[1]) + chance(1)) * kCube, (static_cast<double>(cube[2]) + chance(2)) * kCube};
                    const double away = Length(p - aim);
                    // Among the last few; one that comes again later is sorted out below.
                    const auto last_few = found[t].rbegin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(found[t].size(), 4));
                    auto known = std::ranges::find(found[t].rbegin(), last_few, cube, &Candidate::cube);
                    if (known == last_few) {
                        found[t].push_back({cube, away, p});
                    } else if (away < known->away) {
                        *known = {cube, away, p};
                    }
                }
            }
        }
    });
    std::vector<Candidate> cubes;
    for (const std::vector<Candidate>& of_one : found) cubes.insert(cubes.end(), of_one.begin(), of_one.end());
    std::ranges::stable_sort(cubes, [](const Candidate& a, const Candidate& b) { return std::tie(a.cube, a.away) < std::tie(b.cube, b.away); });
    cubes.erase(std::ranges::unique(cubes, {}, &Candidate::cube).begin(), cubes.end());
    std::vector<Vec3> points;
    std::vector<std::int32_t> all;
    for (const Candidate& candidate : cubes) {
        all.push_back(static_cast<std::int32_t>(points.size()));
        points.push_back(candidate.p);
    }
    for (const std::int32_t i : Apart(points, all, kApart, net.seed + 7)) {
        const Vec3 p = points[static_cast<std::size_t>(i)];
        m_grid.Add(p, p, static_cast<std::uint32_t>(m_places.size()));
        m_places.push_back(p);
    }
}

Vec3 CellNet::Bent(Vec3 p) const {
    if (m_net.bend == 0.0) return p;
    const auto moved = [&](std::size_t axis) { return (2.0 * NoiseAt(p, m_bend[axis]) - 1.0) * m_net.bend * m_net.cell[axis]; };
    return p + Vec3{moved(0), moved(1), moved(2)};
}

double CellNet::ToBorder(Vec3 p, Vec3 normal, double within) const {
    double stays = 1.0;
    if (m_net.open > 0.0) {
        stays = std::clamp((m_rank(NoiseAt(p, m_gaps)) - m_net.open) / std::min(m_net.open, 0.2), 0.0, 1.0);
        if (stays == 0.0) return kInfinity;
    }
    const Vec3 bent = Bent(p), at = Scaled(bent);
    // How the place moves per centimetre over the surface, two ways. It says how far a border is there: bending
    // space draws a border wide or thin, and one that lies along the surface is not on it.
    const double step = 1e-3 * std::ranges::min(m_net.cell);
    const Vec3 aside = Unit(Cross(normal, std::abs(normal.x) < 0.6 ? Vec3{1, 0, 0} : Vec3{0, 1, 0})), ahead = Cross(normal, aside);
    const Vec3 along_aside = (Bent(p + aside * step) - bent) * (1.0 / step), along_ahead = (Bent(p + ahead * step) - bent) * (1.0 / step);

    std::uint32_t own = 0;
    double nearest = kInfinity;
    for (int rings = 1; rings <= kFarthest && nearest > rings; ++rings) {
        m_grid.Around(at, rings, [&](std::uint32_t i) {
            const double away = Length(m_places[i] - at);
            if (away < nearest || (away == nearest && i < own)) nearest = away, own = i;
        });
    }
    if (nearest == kInfinity) return kInfinity;
    // A border within `within` is the one to a place at most twice that farther away than its own.
    const double reach = nearest + 2.0 * within * stays * std::hypot(Length(along_aside), Length(along_ahead)) / std::ranges::min(m_net.cell);
    const Vec3 a = m_places[own];
    double border = kInfinity;
    m_grid.Around(at, static_cast<int>(std::clamp(std::ceil(reach), 1.0, static_cast<double>(kFarthest))), [&](std::uint32_t i) {
        if (i == own) return;
        const Vec3 b = m_places[i];
        // The plane between the two, whose distance is measured in centimetres where the cells are drawn out.
        const Vec3 across = Scaled(b - a);
        const double before = 0.5 * (Dot(b - at, b - at) - Dot(a - at, a - at));
        const double change = std::hypot(Dot(across, along_aside), Dot(across, along_ahead));
        if (before < border * change) border = before / change;
    });
    border /= stays;
    return border <= within ? border : kInfinity;
}

}  // namespace uzp::surface
