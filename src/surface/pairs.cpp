#include "surface/pairs.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <tuple>

namespace uzp::surface {

namespace {

constexpr std::size_t kSamples = 64;   ///< points of a piece that are measured
constexpr double kBoxes = 0.15;        ///< how far apart the faces of two boxes may be, in diagonals
constexpr double kApart = 0.1;         ///< how far apart two pieces may be in the mean, in diagonals

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }

struct Point {
    Vec3 at, facing;
};

struct Body {
    Vec3 low{std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity()};
    Vec3 high{-low.x, -low.y, -low.z};
    std::vector<Point> points;  ///< spread evenly over its area

    [[nodiscard]] double Size() const { return Length(high - low); }
};

std::vector<Body> BodiesOf(const Surface& surface, const Pieces& pieces) {
    std::vector<Body> out(U(pieces.count));
    std::vector<std::vector<std::size_t>> own(out.size());
    for (std::size_t i = 0; i < pieces.triangles.size(); ++i) own[U(pieces.piece[i])].push_back(i);
    for (std::size_t p = 0; p < out.size(); ++p) {
        Body& body = out[p];
        std::vector<double> area;  // of the triangles up to and with each
        double sum = 0.0;
        for (const std::size_t i : own[p]) {
            const auto c = surface.Corners(U(pieces.triangles[i]));
            for (const Vec3& v : c) {
                body.low = {std::min(body.low.x, v.x), std::min(body.low.y, v.y), std::min(body.low.z, v.z)};
                body.high = {std::max(body.high.x, v.x), std::max(body.high.y, v.y), std::max(body.high.z, v.z)};
            }
            area.push_back(sum += Length(Cross(c[1] - c[0], c[2] - c[0])));
        }
        for (std::size_t s = 0; s < kSamples; ++s) {
            const double reach = (static_cast<double>(s) + 0.5) / kSamples * sum;
            const auto k = std::min(static_cast<std::size_t>(std::ranges::lower_bound(area, reach) - area.begin()), area.size() - 1);
            // The R2 sequence, folded into the triangle.
            const double n = static_cast<double>(s) + 1.0;
            double x = std::fmod(n * 0.7548776662466927, 1.0), y = std::fmod(n * 0.5698402909980532, 1.0);
            if (x + y > 1.0) x = 1.0 - x, y = 1.0 - y;
            body.points.push_back({Blend(surface.Corners(U(pieces.triangles[own[p][k]])), {1.0 - x - y, x, y}), pieces.facing[own[p][k]]});
        }
    }
    return out;
}

/// The mean distance from the points of a piece to `piece`, where it faces the same way.
double Away(const Body& from, const Pieces& to, std::int32_t piece, double most) {
    double sum = 0.0;
    for (const Point& point : from.points) {
        const NearestPoint::Hit hit = to.nearest.Find(
            point.at, most, [&](std::int32_t t) { return to.piece[U(t)] == piece && Dot(to.facing[U(t)], point.facing) > 0.0; });
        sum += hit.triangle < 0 ? most : hit.distance;
    }
    return sum / static_cast<double>(from.points.size());
}

bool Alike(const Body& a, const Body& b) {
    const double most = kBoxes * std::max(a.Size(), b.Size());
    const auto near = [&](Vec3 u, Vec3 v) { return std::abs(u.x - v.x) <= most && std::abs(u.y - v.y) <= most && std::abs(u.z - v.z) <= most; };
    return near(a.low, b.low) && near(a.high, b.high);
}

std::vector<std::int32_t> Of(const Surface& surface, std::int32_t material) {
    std::vector<std::int32_t> out;
    for (std::size_t t = 0; t < surface.triangles.size(); ++t) {
        if (surface.material[t] == material) out.push_back(static_cast<std::int32_t>(t));
    }
    return out;
}

std::vector<std::array<Vec3, 3>> CornersOf(const Surface& surface, const std::vector<std::int32_t>& triangles) {
    std::vector<std::array<Vec3, 3>> out;
    for (const std::int32_t t : triangles) out.push_back(surface.Corners(U(t)));
    return out;
}

}  // namespace

Pieces::Pieces(const Surface& surface, std::int32_t material)
    : triangles(Of(surface, material)), nearest(CornersOf(surface, triangles)) {
    std::vector<std::int32_t> parent(surface.points.size());
    std::iota(parent.begin(), parent.end(), 0);
    const auto root = [&](std::int32_t v) {
        while (parent[U(v)] != v) v = parent[U(v)] = parent[U(parent[U(v)])];
        return v;
    };
    for (const std::int32_t t : triangles) {
        const auto& corners = surface.triangles[U(t)];
        const auto& normals = surface.normals[U(t)];
        facing.push_back(normals[0] + normals[1] + normals[2]);
        for (const std::int32_t v : corners) parent[U(root(v))] = root(corners[0]);
    }
    std::vector<std::int32_t> known(parent.size(), -1);
    for (const std::int32_t t : triangles) {
        std::int32_t& id = known[U(root(surface.triangles[U(t)][0]))];
        if (id < 0) id = count++;
        piece.push_back(id);
    }
}

std::vector<std::int32_t> Pair(const Surface& a, const Pieces& of_a, const Surface& b, const Pieces& of_b) {
    const std::vector<Body> first = BodiesOf(a, of_a), second = BodiesOf(b, of_b);
    std::vector<std::vector<std::tuple<double, std::int32_t, std::int32_t>>> found(first.size());
    uv::ParallelFor(first.size(), uv::Workers(), [&](std::size_t i) {
        for (std::size_t k = 0; k < second.size(); ++k) {
            if (!Alike(first[i], second[k])) continue;
            const double most = std::max(first[i].Size(), second[k].Size());
            const double apart = std::max(Away(first[i], of_b, static_cast<std::int32_t>(k), most), Away(second[k], of_a, static_cast<std::int32_t>(i), most));
            if (apart <= kApart * most) found[i].emplace_back(apart, static_cast<std::int32_t>(i), static_cast<std::int32_t>(k));
        }
    });
    std::vector<std::tuple<double, std::int32_t, std::int32_t>> pairs;
    for (const auto& each : found) pairs.insert(pairs.end(), each.begin(), each.end());
    std::ranges::sort(pairs);
    std::vector<std::int32_t> out(first.size(), -1);
    std::vector<bool> taken(second.size(), false);
    for (const auto& [apart, i, k] : pairs) {
        if (out[U(i)] >= 0 || taken[U(k)]) continue;
        out[U(i)] = k;
        taken[U(k)] = true;
    }
    return out;
}

}  // namespace uzp::surface
