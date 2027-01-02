#include "surface/panels.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <utility>

#include "surface/placing.h"
#include "surface/relax.h"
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

    [[nodiscard]] Vec2 Turned(Vec2 v) const { return {v.x * cosine - v.y * sine, v.x * sine + v.y * cosine}; }
    [[nodiscard]] Vec2 operator()(Vec2 v) const { return Turned(v) + move; }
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

Panels LayFlat(const Surface& surface, const std::vector<std::int32_t>& triangles, Vec3 up, double even_cm) {
    Panels out;
    out.flat.resize(surface.triangles.size()), out.curve.resize(surface.triangles.size()), out.part.assign(surface.triangles.size(), -1), out.side.resize(surface.triangles.size());
    const std::vector<double> sides = SheetSides(surface, triangles);

    // Triangles on both sides of an edge belong to one panel, unless the UV is cut there.
    std::map<std::pair<std::int32_t, std::int32_t>, std::vector<Side>> edges;
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        const Tri& tri = surface.triangles[U(triangles[i])];
        for (std::size_t k = 0; k < 3; ++k) edges[std::minmax(tri[k], tri[(k + 1) % 3])].push_back({i, k, tri[k] < tri[(k + 1) % 3]});
    }
    std::vector<std::size_t> root(triangles.size()), corner_root(3 * triangles.size());
    std::iota(root.begin(), root.end(), std::size_t{0});
    std::iota(corner_root.begin(), corner_root.end(), std::size_t{0});
    const auto find = [](std::vector<std::size_t>& parent, std::size_t i) {
        while (parent[i] != i) i = parent[i] = parent[parent[i]];
        return i;
    };
    const auto join = [&](std::vector<std::size_t>& parent, std::size_t a, std::size_t b) {
        a = find(parent, a), b = find(parent, b);
        parent[std::max(a, b)] = std::min(a, b);
    };
    std::vector<std::pair<Side, Side>> cuts;
    for (const auto& [edge, both] : edges) {
        if (both.size() != 2 || both[0].up == both[1].up) continue;
        const auto& a = surface.uv[U(triangles[both[0].triangle])];
        const auto& b = surface.uv[U(triangles[both[1].triangle])];
        const auto same = [](const mesh::Float2& p, const mesh::Float2& q) { return std::abs(p.u - q.u) + std::abs(p.v - q.v) < 1e-5f; };
        if (same(a[both[0].corner], b[(both[1].corner + 1) % 3]) && same(a[(both[0].corner + 1) % 3], b[both[1].corner])) {
            join(root, both[0].triangle, both[1].triangle);
            const auto corner = [&](const Side& side, std::size_t next) { return 3 * side.triangle + (side.corner + next) % 3; };
            join(corner_root, corner(both[0], 0), corner(both[1], 1)), join(corner_root, corner(both[0], 1), corner(both[1], 0));
        } else {
            cuts.emplace_back(both[0], both[1]);
        }
    }
    std::vector<std::size_t> panel_of(triangles.size());
    std::vector<std::vector<std::size_t>> panels;
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        const std::size_t first = find(root, i);  // the lowest of its panel, so met before the others
        if (first == i) panel_of[i] = panels.size(), panels.emplace_back();
        panel_of[i] = panel_of[first];
        panels[panel_of[i]].push_back(i);
    }

    // Each in centimetres, as seen from outside, settled, its own up upwards.
    std::vector<double> area(panels.size());
    std::vector<std::vector<double>> stretches(panels.size()), weights(panels.size());
    for (std::size_t c = 0; c < corner_root.size(); ++c) find(corner_root, c);
    uv::ParallelFor(panels.size(), uv::Workers(), [&](std::size_t p) {
        uv::Piece panel;
        std::vector<Vec2> flat;
        std::map<std::size_t, std::int32_t> known;
        double sheet = 0.0;
        for (const std::size_t i : panels[p]) {
            const std::size_t t = U(triangles[i]);
            Tri tri{};
            for (std::size_t k = 0; k < 3; ++k) {
                std::size_t corner = 3 * i + k;
                while (corner_root[corner] != corner) corner = corner_root[corner];
                const auto [at, added] = known.try_emplace(corner, static_cast<std::int32_t>(flat.size()));
                if (added) {
                    panel.points.push_back(surface.points[U(surface.triangles[t][k])]);
                    flat.push_back(Vec2{surface.uv[t][k].u, surface.uv[t][k].v} * sides[i]);
                }
                tri[k] = at->second;
            }
            panel.triangles.push_back(tri);
            out.side[t] = sides[i];
            sheet += Cross(flat[U(tri[1])] - flat[U(tri[0])], flat[U(tri[2])] - flat[U(tri[0])]);
        }
        if (sheet < 0.0) {
            for (Vec2& c : flat) c.x = -c.x;  // a mirrored island
        }
        // How long the two ways of the plane are on the surface at a triangle, and how far from square: E, F and G.
        const auto metric = [&](const Tri& tri) {
            const Vec3 from = panel.points[U(tri[0])], b = panel.points[U(tri[1])] - from, c = panel.points[U(tri[2])] - from;
            const Vec2 q = flat[U(tri[1])] - flat[U(tri[0])], r = flat[U(tri[2])] - flat[U(tri[0])];
            const double det = Cross(q, r);
            if (!(det > 0.0)) return std::array<double, 4>{};
            const Vec3 across = (b * r.y - c * q.y) * (1.0 / det), along = (c * q.x - b * r.x) * (1.0 / det);
            return std::array<double, 4>{Dot(across, across), Dot(across, along), Dot(along, along), det};
        };
        // A sheet that is stretched one way, all over the island, is made even: by the root of the mean of them.
        const auto true_size = [&] {
            std::array<double, 4> mean{};
            for (const Tri& tri : panel.triangles) {
                const std::array<double, 4> at = metric(tri);
                for (std::size_t k = 0; k < 3; ++k) mean[k] += at[k] * at[3];
                mean[3] += at[3];
            }
            const double e = mean[0] / mean[3], f = mean[1] / mean[3], g = mean[2] / mean[3], det = std::sqrt(std::max(e * g - f * f, 0.0));
            const double by = 1.0 / std::sqrt(e + g + 2.0 * det);
            if (!(det > 0.0) || !std::isfinite(by)) return;
            for (Vec2& c : flat) c = Vec2{(e + det) * c.x + f * c.y, f * c.x + (g + det) * c.y} * by;
        };
        true_size();
        const uv::Piece ironed = Ironed(panel, even_cm);
        Relax(ironed, flat, even_cm);
        true_size();  // the way down into the folds counts again, on the whole
        const std::vector<std::array<Vec2, 3>> curves = Curves(ironed, flat);

        Vec2 slope;
        for (const Tri& tri : panel.triangles) {
            const Vec3 from = panel.points[U(tri[0])];
            const double b = Dot(panel.points[U(tri[1])] - from, up), c = Dot(panel.points[U(tri[2])] - from, up);
            const Vec2 q = flat[U(tri[1])] - flat[U(tri[0])], r = flat[U(tri[2])] - flat[U(tri[0])];
            slope = slope + Vec2{b * r.y - c * q.y, c * q.x - b * r.x};
            const std::array<double, 4> at = metric(tri);
            if (!(at[3] > 0.0)) continue;
            area[p] += at[3];
            const double middle = (at[0] + at[2]) / 2.0, spread = std::hypot((at[0] - at[2]) / 2.0, at[1]);
            stretches[p].push_back(std::sqrt((middle + spread) / std::max(middle - spread, 1e-9 * middle)));
            weights[p].push_back(at[3]);
        }
        const double steep = Length(slope);
        Place turn;  // one that faces that way stays as it lies on the sheet
        if (steep > 1e-3 * area[p]) turn.cosine = slope.y / steep, turn.sine = slope.x / steep;
        for (std::size_t n = 0; n < panels[p].size(); ++n) {
            const std::size_t t = U(triangles[panels[p][n]]);
            for (std::size_t k = 0; k < 3; ++k) out.flat[t][k] = turn(flat[U(panel.triangles[n][k])]), out.curve[t][k] = turn.Turned(curves[n][k]);
        }
    });
    std::vector<double> all, their;
    for (std::size_t p = 0; p < panels.size(); ++p) {
        all.insert(all.end(), stretches[p].begin(), stretches[p].end()), their.insert(their.end(), weights[p].begin(), weights[p].end());
    }
    if (!all.empty()) out.stretch = uv::WeightedQuantile(all, their, 0.9);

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
        for (Vec2& c : out.curve[t]) c = place[panel_of[i]].Turned(c);
    }
    for (const Stitch& stitch : stitches) {
        double off = 0.0;
        for (std::size_t end = 0; end < 2; ++end) off += Length(place[stitch.panel[0]](stitch.ends[0][end]) - place[stitch.panel[1]](stitch.ends[1][end])) / 2.0;
        if (off > kFits) out.seams_cm += stitch.length;
    }
    return out;
}

}  // namespace uzp::surface
