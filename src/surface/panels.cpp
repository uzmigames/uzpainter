#include "surface/panels.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <utility>

#include "surface/placing.h"
#include "uv/flatten.h"

namespace uzp::surface {

namespace {

using uv::Vec2;

constexpr double kFits = 0.1;      ///< centimetres, the mean distance of two edges that are sewn without a break
constexpr double kMostTurn = 0.6;  ///< radians: a panel whose own up differs by more is cut another way on purpose

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }

/// Where a panel lies: turned, then moved.
struct Place {
    double cosine = 1.0, sine = 0.0;
    Vec2 move;

    [[nodiscard]] Vec2 operator()(Vec2 v) const { return Vec2{v.x * cosine - v.y * sine, v.x * sine + v.y * cosine} + move; }
};

/// An edge that the UV cuts: the panel on each side and its ends there, in the plane of that panel.
struct Stitch {
    std::array<std::size_t, 2> panel{};
    std::array<std::array<Vec2, 2>, 2> ends{};
    double length = 0.0;
};

struct Side {
    std::size_t triangle = 0, corner = 0;
    bool up = false;  ///< from the lower point to the higher one
};

/// The place of side `to` of `stitches` against the other side, which lies at `there`; true when the edges fit.
bool Sew(const std::vector<std::pair<const Stitch*, std::size_t>>& stitches, const Place& there, Place& place) {
    Vec2 from, to;
    double weight = 0.0;
    for (const auto& [stitch, side] : stitches) {
        for (std::size_t end = 0; end < 2; ++end) {
            from = from + stitch->ends[side][end] * stitch->length, to = to + there(stitch->ends[1 - side][end]) * stitch->length;
            weight += stitch->length;
        }
    }
    from = from * (1.0 / weight), to = to * (1.0 / weight);
    double along = 0.0, across = 0.0;
    for (const auto& [stitch, side] : stitches) {
        for (std::size_t end = 0; end < 2; ++end) {
            const Vec2 a = stitch->ends[side][end] - from, b = there(stitch->ends[1 - side][end]) - to;
            along += stitch->length * Dot(a, b), across += stitch->length * Cross(a, b);
        }
    }
    const double turn = std::atan2(across, along);
    const auto at = [&](double angle) {
        Place out{std::cos(angle), std::sin(angle), {}};
        out.move = to - out(from);
        return out;
    };
    place = at(turn);
    double off = 0.0;
    for (const auto& [stitch, side] : stitches) {
        for (std::size_t end = 0; end < 2; ++end) off += stitch->length * Length(place(stitch->ends[side][end]) - there(stitch->ends[1 - side][end]));
    }
    if (std::abs(turn) <= kMostTurn && off / weight <= kFits) return true;
    place = at(0.0);
    return false;
}

}  // namespace

Panels LayFlat(const Surface& surface, const std::vector<std::int32_t>& triangles, Vec3 up) {
    Panels out;
    out.flat.resize(surface.triangles.size()), out.part.assign(surface.triangles.size(), -1), out.side.resize(surface.triangles.size());
    const std::vector<double> sides = SheetSides(surface, triangles);

    // Triangles on both sides of an edge belong to one panel, unless the UV is cut there.
    std::map<std::pair<std::int32_t, std::int32_t>, std::vector<Side>> edges;
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        const Tri& tri = surface.triangles[U(triangles[i])];
        for (std::size_t k = 0; k < 3; ++k) edges[std::minmax(tri[k], tri[(k + 1) % 3])].push_back({i, k, tri[k] < tri[(k + 1) % 3]});
    }
    std::vector<std::size_t> root(triangles.size());
    std::iota(root.begin(), root.end(), std::size_t{0});
    const auto top = [&](std::size_t i) {
        while (root[i] != i) i = root[i] = root[root[i]];
        return i;
    };
    std::vector<std::pair<Side, Side>> cuts;
    for (const auto& [edge, both] : edges) {
        if (both.size() != 2 || both[0].up == both[1].up) continue;
        const auto& a = surface.uv[U(triangles[both[0].triangle])];
        const auto& b = surface.uv[U(triangles[both[1].triangle])];
        const auto same = [](const mesh::Float2& p, const mesh::Float2& q) { return std::abs(p.u - q.u) + std::abs(p.v - q.v) < 1e-5f; };
        if (same(a[both[0].corner], b[(both[1].corner + 1) % 3]) && same(a[(both[0].corner + 1) % 3], b[both[1].corner])) {
            root[std::max(top(both[0].triangle), top(both[1].triangle))] = std::min(top(both[0].triangle), top(both[1].triangle));
        } else {
            cuts.emplace_back(both[0], both[1]);
        }
    }
    std::vector<std::size_t> panel_of(triangles.size());
    std::vector<std::vector<std::size_t>> panels;
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        const std::size_t first = top(i);  // the lowest of its panel, so met before the others
        if (first == i) panel_of[i] = panels.size(), panels.emplace_back();
        panel_of[i] = panel_of[first];
        panels[panel_of[i]].push_back(i);
    }

    // Each in centimetres, as seen from outside, its own up upwards.
    std::vector<double> area(panels.size()), stretches, weights;
    for (std::size_t p = 0; p < panels.size(); ++p) {
        double sheet = 0.0;
        for (const std::size_t i : panels[p]) {
            const std::size_t t = U(triangles[i]);
            for (std::size_t k = 0; k < 3; ++k) out.flat[t][k] = Vec2{surface.uv[t][k].u, surface.uv[t][k].v} * sides[i];
            out.side[t] = sides[i];
            sheet += Cross(out.flat[t][1] - out.flat[t][0], out.flat[t][2] - out.flat[t][0]);
        }
        // How long the two ways of the plane are on the surface at a triangle, and how far from square: E, F and G.
        const auto metric = [&](std::size_t t) {
            const std::array<Vec3, 3> corners = surface.Corners(t);
            const Vec3 b = corners[1] - corners[0], c = corners[2] - corners[0];
            const Vec2 q = out.flat[t][1] - out.flat[t][0], r = out.flat[t][2] - out.flat[t][0];
            const double det = Cross(q, r);
            if (!(det > 0.0)) return std::array<double, 4>{};
            const Vec3 across = (b * r.y - c * q.y) * (1.0 / det), along = (c * q.x - b * r.x) * (1.0 / det);
            return std::array<double, 4>{Dot(across, across), Dot(across, along), Dot(along, along), det};
        };
        // A sheet that is stretched one way, all over the island, is made even: by the root of the mean of them.
        std::array<double, 4> mean{};
        for (const std::size_t i : panels[p]) {
            const std::size_t t = U(triangles[i]);
            if (sheet < 0.0) {
                for (Vec2& c : out.flat[t]) c.x = -c.x;  // a mirrored island
            }
            const std::array<double, 4> at = metric(t);
            for (std::size_t k = 0; k < 3; ++k) mean[k] += at[k] * at[3];
            mean[3] += at[3];
        }
        const double e = mean[0] / mean[3], f = mean[1] / mean[3], g = mean[2] / mean[3], det = std::sqrt(std::max(e * g - f * f, 0.0));
        const double by = 1.0 / std::sqrt(e + g + 2.0 * det);
        const bool even = det > 0.0 && std::isfinite(by);
        area[p] = std::abs(sheet);
        Vec2 slope;
        for (const std::size_t i : panels[p]) {
            const std::size_t t = U(triangles[i]);
            if (even) {
                for (Vec2& c : out.flat[t]) c = Vec2{(e + det) * c.x + f * c.y, f * c.x + (g + det) * c.y} * by;
            }
            const std::array<Vec3, 3> corners = surface.Corners(t);
            const double b = Dot(corners[1] - corners[0], up), c = Dot(corners[2] - corners[0], up);
            const Vec2 q = out.flat[t][1] - out.flat[t][0], r = out.flat[t][2] - out.flat[t][0];
            slope = slope + Vec2{b * r.y - c * q.y, c * q.x - b * r.x};
            const std::array<double, 4> at = metric(t);
            if (!(at[3] > 0.0)) continue;
            const double middle = (at[0] + at[2]) / 2.0, spread = std::hypot((at[0] - at[2]) / 2.0, at[1]);
            stretches.push_back(std::sqrt((middle + spread) / std::max(middle - spread, 1e-9 * middle)));
            weights.push_back(at[3]);
        }
        const double steep = Length(slope);
        if (!(steep > 1e-3 * area[p])) continue;  // it faces that way: as it lies on the sheet
        const Place turn{slope.y / steep, slope.x / steep, {}};
        for (const std::size_t i : panels[p]) {
            for (Vec2& c : out.flat[U(triangles[i])]) c = turn(c);
        }
    }
    if (!stretches.empty()) out.stretch = uv::WeightedQuantile(stretches, weights, 0.9);

    std::vector<Stitch> stitches;
    std::map<std::pair<std::size_t, std::size_t>, std::vector<std::size_t>> between;
    std::map<std::pair<std::size_t, std::size_t>, double> length;
    for (const auto& [a, b] : cuts) {
        const auto corner = [&](const Side& side, std::size_t next) { return out.flat[U(triangles[side.triangle])][(side.corner + next) % 3]; };
        const Tri& tri = surface.triangles[U(triangles[a.triangle])];
        Stitch stitch;
        stitch.panel = {panel_of[a.triangle], panel_of[b.triangle]};
        stitch.ends = {{{corner(a, 0), corner(a, 1)}, {corner(b, 1), corner(b, 0)}}};
        stitch.length = Length(surface.points[U(tri[(a.corner + 1) % 3])] - surface.points[U(tri[a.corner])]);
        const std::pair<std::size_t, std::size_t> pair = std::minmax(stitch.panel[0], stitch.panel[1]);
        between[pair].push_back(stitches.size()), length[pair] += stitch.length;
        stitches.push_back(stitch);
    }

    // The largest first, then always the one with the longest cut towards what lies there already.
    std::vector<Place> place(panels.size());
    std::vector<std::int32_t> part(panels.size(), -1);
    for (std::size_t count = 0; count < panels.size(); ++count) {
        std::pair<std::size_t, std::size_t> best{};
        double longest = 0.0;
        for (const auto& [pair, cm] : length) {
            if ((part[pair.first] < 0) != (part[pair.second] < 0) && cm > longest) best = pair, longest = cm;
        }
        if (longest > 0.0) {
            const std::size_t next = part[best.first] < 0 ? best.first : best.second, there = next == best.first ? best.second : best.first;
            std::vector<std::pair<const Stitch*, std::size_t>> edge;
            for (const std::size_t s : between[best]) edge.emplace_back(&stitches[s], stitches[s].panel[0] == next ? 0u : 1u);
            part[next] = Sew(edge, place[there], place[next]) ? part[there] : static_cast<std::int32_t>(out.parts++);
            continue;
        }
        std::size_t next = panels.size();
        for (std::size_t p = 0; p < panels.size(); ++p) {
            if (part[p] < 0 && (next == panels.size() || area[p] > area[next])) next = p;
        }
        Vec2 low{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()}, high = low * -1.0;
        for (const std::size_t i : panels[next]) {
            for (const Vec2& c : out.flat[U(triangles[i])]) low = {std::min(low.x, c.x), std::min(low.y, c.y)}, high = {std::max(high.x, c.x), std::max(high.y, c.y)};
        }
        place[next].move = (low + high) * -0.5;
        part[next] = static_cast<std::int32_t>(out.parts++);
    }
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        const std::size_t t = U(triangles[i]);
        out.part[t] = part[panel_of[i]];
        for (Vec2& c : out.flat[t]) c = place[panel_of[i]](c);
    }
    for (const Stitch& stitch : stitches) {
        double off = 0.0;
        for (std::size_t end = 0; end < 2; ++end) off += Length(place[stitch.panel[0]](stitch.ends[0][end]) - place[stitch.panel[1]](stitch.ends[1][end])) / 2.0;
        if (off > kFits) out.seams_cm += stitch.length;
    }
    return out;
}

}  // namespace uzp::surface
