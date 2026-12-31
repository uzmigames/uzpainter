#include "detail/turn.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numbers>
#include <numeric>
#include <set>
#include <utility>

#include "surface/sampling.h"

namespace uzp::detail {

namespace {

using surface::Surface;
using uv::Vec2;
using uv::Vec3;

constexpr double kLong = 1.6;    ///< a part this many times as long as wide has its long way from its shape
constexpr double kOpen = 0.35;   ///< of its size: how far its middle is from its open rim, to have the way from there
constexpr double kSameUv = 1e6;  ///< corners nearer than one part of this are one

class Joined {
public:
    explicit Joined(std::size_t count) : parent_(count) { std::iota(parent_.begin(), parent_.end(), std::size_t{0}); }
    std::size_t Find(std::size_t i) {
        while (parent_[i] != i) i = parent_[i] = parent_[parent_[i]];
        return i;
    }
    void Join(std::size_t a, std::size_t b) { parent_[Find(a)] = Find(b); }

private:
    std::vector<std::size_t> parent_;
};

/// Joins the faces that share a corner; `key(i, k)` names corner k of face i.
template <typename Key>
Joined Together(std::size_t count, const Key& key) {
    Joined out(count);
    std::map<decltype(key(std::size_t{}, std::size_t{})), std::size_t> first;
    for (std::size_t i = 0; i < count; ++i) {
        for (std::size_t k = 0; k < 3; ++k) out.Join(i, first.try_emplace(key(i, k), i).first->second);
    }
    return out;
}

struct Longest {
    double first = 0.0, second = 0.0;  ///< the two largest eigenvalues
    Vec3 way;                          ///< of the first
};
/// Of a symmetric matrix, by Jacobi's rotations.
Longest LongestOf(std::array<std::array<double, 3>, 3> a) {
    std::array<std::array<double, 3>, 3> ways{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    constexpr std::array<std::array<std::size_t, 2>, 3> kPairs{{{0, 1}, {0, 2}, {1, 2}}};
    for (int sweep = 0; sweep < 32; ++sweep) {
        for (const auto& [p, q] : kPairs) {
            if (std::abs(a[p][q]) <= 1e-15 * (std::abs(a[p][p]) + std::abs(a[q][q]))) continue;
            const double angle = 0.5 * std::atan2(2.0 * a[p][q], a[q][q] - a[p][p]), c = std::cos(angle), s = std::sin(angle);
            const auto turn = [c, s](double& x, double& y) {
                const double was = x;
                x = c * was - s * y;
                y = s * was + c * y;
            };
            for (std::size_t k = 0; k < 3; ++k) turn(a[k][p], a[k][q]);
            for (std::size_t k = 0; k < 3; ++k) turn(a[p][k], a[q][k]);
            for (std::size_t k = 0; k < 3; ++k) turn(ways[k][p], ways[k][q]);
        }
    }
    std::array<std::size_t, 3> order{0, 1, 2};
    std::ranges::sort(order, [&](std::size_t x, std::size_t y) { return a[x][x] > a[y][y]; });
    return {a[order[0]][order[0]], a[order[1]][order[1]], {ways[0][order[0]], ways[1][order[0]], ways[2][order[0]]}};
}

struct Face {
    std::size_t triangle = 0;
    std::array<Vec3, 3> p;
    Vec3 centre;
    double area = 0.0;
    std::int16_t region = -1;
};
using Faces = std::vector<Face>;
using Some = std::vector<std::size_t>;  ///< places in `Faces`

double AreaOf(const Faces& faces, const Some& some) {
    double area = 0.0;
    for (const std::size_t i : some) area += faces[i].area;
    return area;
}

/// The long way of a part in space. A short tooth is as wide as it is long: from the middle of its open rim to its own
/// middle is its way up.
Vec3 LongWay(const Surface& surface, const Faces& faces, const Some& part) {
    const double area = AreaOf(faces, part);
    if (!(area > 0.0)) return {};
    Vec3 middle;
    for (const std::size_t i : part) middle = middle + faces[i].centre * (faces[i].area / area);
    std::array<std::array<double, 3>, 3> spread{};
    double square = 0.0;
    for (const std::size_t i : part) {
        const Vec3 d = faces[i].centre - middle;
        const std::array<double, 3> v{d.x, d.y, d.z};
        for (std::size_t r = 0; r < 3; ++r) {
            for (std::size_t c = 0; c < 3; ++c) spread[r][c] += v[r] * v[c] * faces[i].area;
        }
        square += Dot(d, d) * faces[i].area;
    }
    const Longest longest = LongestOf(spread);
    if (std::sqrt(longest.first / std::max(longest.second, 1e-20)) >= kLong) return longest.way;

    std::map<std::pair<std::int32_t, std::int32_t>, int> sides;
    for (const std::size_t i : part) {
        const uv::Tri& t = surface.triangles[faces[i].triangle];
        for (std::size_t k = 0; k < 3; ++k) ++sides[{std::min(t[k], t[(k + 1) % 3]), std::max(t[k], t[(k + 1) % 3])}];
    }
    Vec3 rim;
    double ends = 0.0;
    for (const auto& [side, times] : sides) {
        if (times != 1) continue;
        rim = rim + surface.points[static_cast<std::size_t>(side.first)] + surface.points[static_cast<std::size_t>(side.second)];
        ends += 2.0;
    }
    if (ends == 0.0) return longest.way;
    const Vec3 up = middle - rim * (1.0 / ends);
    return Length(up) > kOpen * std::sqrt(square / area) ? surface::Unit(up) : longest.way;
}

/// `way` on the sheet, to the right and down, summed over the faces by their area.
Vec2 OnSheet(const Surface& surface, const Faces& faces, const Some& some, Vec3 way) {
    Vec2 out;
    for (const std::size_t i : some) {
        const Vec3 a = faces[i].p[1] - faces[i].p[0], b = faces[i].p[2] - faces[i].p[0];
        const double aa = Dot(a, a), ab = Dot(a, b), bb = Dot(b, b), det = aa * bb - ab * ab;
        if (!(det > 1e-16)) continue;
        // Within the face `way` is a mix of its two sides; the same mix of the sides on the sheet is the way there.
        const double wa = Dot(way, a), wb = Dot(way, b), x = (bb * wa - ab * wb) / det, y = (aa * wb - ab * wa) / det;
        const auto& at = surface.uv[faces[i].triangle];
        const Vec2 e{double{at[1].u} - at[0].u, double{at[0].v} - at[1].v}, f{double{at[2].u} - at[0].u, double{at[0].v} - at[2].v};
        out = out + (e * x + f * y) * faces[i].area;
    }
    return out;
}

}  // namespace

Turns TurnIslands(const Surface& surface, std::int32_t material, const RegionMap& map, const std::vector<bool>& turned, std::uint32_t side) {
    Faces faces;
    std::vector<std::size_t> place(surface.triangles.size());
    for (std::size_t t = 0; t < surface.triangles.size(); ++t) {
        if (surface.material[t] != material) continue;
        const auto p = surface.Corners(t);
        const auto& at = surface.uv[t];
        place[t] = faces.size();
        faces.push_back({t, p, (p[0] + p[1] + p[2]) * (1.0 / 3.0), Length(Cross(p[1] - p[0], p[2] - p[0])) / 2.0,
                         map.At((double{at[0].u} + at[1].u + at[2].u) / 3.0, (double{at[0].v} + at[1].v + at[2].v) / 3.0)});
    }
    // A part is what hangs together in space within one region: a horn, a tooth.
    Joined parts = Together(faces.size(), [&](std::size_t i, std::size_t k) { return std::pair(surface.triangles[faces[i].triangle][k], faces[i].region); });
    Joined islands = Together(faces.size(), [&](std::size_t i, std::size_t k) {
        const mesh::Float2 at = surface.uv[faces[i].triangle][k];
        return std::pair(std::llround(double{at.u} * kSameUv), std::llround(double{at.v} * kSameUv));
    });
    std::map<std::size_t, Some> of_part;
    std::map<std::size_t, std::map<std::size_t, Some>> of_island;  // its parts with a direction
    for (std::size_t i = 0; i < faces.size(); ++i) {
        if (faces[i].region < 0 || !turned[static_cast<std::size_t>(faces[i].region)]) continue;
        of_part[parts.Find(i)].push_back(i);
        of_island[islands.Find(i)][parts.Find(i)].push_back(i);
    }

    Turns out;
    std::map<std::size_t, Vec2> angle;  // cosine and sine, by island
    for (const auto& [island, its] : of_island) {
        // Of an island with several parts, the one that covers the most of it counts.
        const auto widest = std::ranges::max_element(its, {}, [&](const auto& part) { return AreaOf(faces, part.second); });
        const Vec2 way = OnSheet(surface, faces, widest->second, LongWay(surface, faces, of_part.at(widest->first)));
        const double length = Length(way);
        Vec2 turn = length > 1e-12 ? Vec2{way.y / length, way.x / length} : Vec2{1.0, 0.0};
        // Fibres look the same both ways, so half a turn is enough.
        if (turn.y < 0.0) turn = turn * -1.0;
        if (turn.y == 0.0) turn = {1.0, 0.0};
        angle[island] = turn;
        out.degrees.push_back(std::atan2(turn.y, turn.x) * 180.0 / std::numbers::pi);
    }

    out.image.width = out.image.height = side;
    out.image.channels = 3;
    out.image.bitDepth = 8;
    out.image.samples.assign(std::size_t{side} * side * 3, 0);
    const surface::Texels texels = surface::Rasterize(surface, material, side);
    std::set<std::size_t> seen;
    for (const std::uint32_t texel : texels.covered) {
        const auto found = angle.find(islands.Find(place[static_cast<std::size_t>(texels.triangle[texel])]));
        if (found != angle.end()) seen.insert(found->first);
        const Vec2 turn = found == angle.end() ? Vec2{1.0, 0.0} : found->second;
        surface::Put(out.image, texel, {turn.x * 0.5 + 0.5, turn.y * 0.5 + 0.5, 0.0, 1.0});
    }
    out.islands_unseen = angle.size() - seen.size();
    // Over the whole sheet, so that the small mips mix no angle with a colour that is none.
    surface::Fill(out.image, surface::NearestTexels(texels, side), {1.0, 0.5, 0.0, 1.0});
    return out;
}

}  // namespace uzp::detail
