#include "surface/strand.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <queue>
#include <utility>

namespace uzp::surface {

namespace {

constexpr double kInfinity = std::numeric_limits<double>::infinity();
constexpr std::size_t kFineTriangles = 20'000;
constexpr int kMostLevels = 4;

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }

/// The arrival at `c` of a front that is at `a` and `b` after `da` and `db`; infinite when it does not
/// come through the triangle.
double Arrival(Vec3 c, Vec3 a, double da, Vec3 b, double db) {
    const Vec3 ea = a - c, eb = b - c;
    const double aa = Dot(ea, ea), ab = Dot(ea, eb), bb = Dot(eb, eb), det = aa * bb - ab * ab;
    if (!(det > 1e-14 * aa * bb)) return kInfinity;
    const double one = (aa - 2.0 * ab + bb) / det;
    const double mixed = ((bb - ab) * da + (aa - ab) * db) / det;
    const double both = (bb * da * da - 2.0 * ab * da * db + aa * db * db) / det;
    const double root = mixed * mixed - one * (both - 1.0);
    if (root < 0.0) return kInfinity;
    const double t = (mixed + std::sqrt(root)) / one;
    const bool through = bb * (da - t) - ab * (db - t) < 0.0 && aa * (db - t) - ab * (da - t) < 0.0;
    return through ? t : kInfinity;
}

/// Each triangle in four, `m` new points on its edges: [a, ab, ca], [ab, b, bc], [ca, bc, c], [ab, bc, ca].
void Quarter(std::vector<Vec3>& points, std::vector<Tri>& triangles) {
    std::map<std::pair<std::int32_t, std::int32_t>, std::int32_t> middles;
    const auto middle = [&](std::int32_t a, std::int32_t b) {
        const auto [found, added] = middles.try_emplace(std::minmax(a, b), static_cast<std::int32_t>(points.size()));
        if (added) points.push_back((points[U(a)] + points[U(b)]) * 0.5);
        return found->second;
    };
    std::vector<Tri> out;
    out.reserve(triangles.size() * 4);
    for (const Tri& t : triangles) {
        const std::int32_t ab = middle(t[0], t[1]), bc = middle(t[1], t[2]), ca = middle(t[2], t[0]);
        out.insert(out.end(), {{t[0], ab, ca}, {ab, t[1], bc}, {ca, bc, t[2]}, {ab, bc, ca}});
    }
    triangles = std::move(out);
}

}  // namespace

std::vector<double> SurfaceDistance(const std::vector<Vec3>& points, const std::vector<Tri>& triangles,
                                    const std::vector<std::int32_t>& sources) {
    std::vector<std::uint32_t> first(points.size() + 1, 0), around(triangles.size() * 3);
    for (const Tri& t : triangles) {
        for (const std::int32_t v : t) ++first[U(v) + 1];
    }
    for (std::size_t v = 0; v < points.size(); ++v) first[v + 1] += first[v];
    std::vector<std::uint32_t> next(first.begin(), first.end() - 1);
    for (std::size_t t = 0; t < triangles.size(); ++t) {
        for (const std::int32_t v : triangles[t]) around[next[U(v)]++] = static_cast<std::uint32_t>(t);
    }
    std::vector<double> distance(points.size(), kInfinity);
    using Entry = std::pair<double, std::int32_t>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> front;
    for (const std::int32_t source : sources) {
        distance[U(source)] = 0.0;
        front.emplace(0.0, source);
    }
    while (!front.empty()) {
        const auto [reached, v] = front.top();
        front.pop();
        if (reached > distance[U(v)]) continue;
        for (std::uint32_t i = first[U(v)]; i < first[U(v) + 1]; ++i) {
            const Tri& t = triangles[around[i]];
            const std::size_t k = t[0] == v ? 0 : t[1] == v ? 1 : 2;
            const std::int32_t others[2] = {t[(k + 1) % 3], t[(k + 2) % 3]};
            for (int side = 0; side < 2; ++side) {
                const std::int32_t c = others[side], o = others[1 - side];
                double arrival = reached + Length(points[U(c)] - points[U(v)]);
                if (distance[U(o)] < kInfinity) {
                    arrival = std::min(arrival, Arrival(points[U(c)], points[U(v)], reached, points[U(o)], distance[U(o)]));
                }
                if (arrival < distance[U(c)] - 1e-12) {
                    distance[U(c)] = arrival;
                    front.emplace(arrival, c);
                }
            }
        }
    }
    return distance;
}

Strand::Strand(const Surface& surface, const std::vector<std::int32_t>& piece, const std::vector<std::int32_t>& roots) {
    std::map<std::int32_t, std::int32_t> own;
    std::vector<Vec3> points;
    for (const std::int32_t triangle : piece) {
        Tri t{};
        for (std::size_t k = 0; k < 3; ++k) {
            const std::int32_t v = surface.triangles[U(triangle)][k];
            const auto [found, added] = own.try_emplace(v, static_cast<std::int32_t>(points.size()));
            if (added) points.push_back(surface.points[U(v)]);
            t[k] = found->second;
        }
        m_triangles.push_back(t);
    }
    std::vector<char> is_root(points.size(), 0);
    for (const std::int32_t v : roots) is_root[U(own.at(v))] = 1;
    for (; m_levels < kMostLevels && m_triangles.size() < kFineTriangles; ++m_levels) {
        const std::size_t before = points.size();
        std::vector<Tri> coarse = m_triangles;
        Quarter(points, m_triangles);
        // The middle of an edge of the root is of the root, when the edge is of one triangle.
        is_root.resize(points.size(), 0);
        std::vector<int> uses(points.size() - before, 0);
        for (std::size_t t = 0; t < coarse.size(); ++t) {
            for (const std::int32_t m : {m_triangles[4 * t][1], m_triangles[4 * t + 1][2], m_triangles[4 * t][2]}) ++uses[U(m) - before];
        }
        for (std::size_t t = 0; t < coarse.size(); ++t) {
            const Tri& c = coarse[t];
            const std::int32_t middles[3] = {m_triangles[4 * t][1], m_triangles[4 * t + 1][2], m_triangles[4 * t][2]};
            for (std::size_t k = 0; k < 3; ++k) {
                if (uses[U(middles[k]) - before] == 1 && is_root[U(c[k])] && is_root[U(c[(k + 1) % 3])]) is_root[U(middles[k])] = 1;
            }
        }
    }
    std::vector<std::int32_t> sources;
    for (std::size_t v = 0; v < points.size(); ++v) {
        if (is_root[v]) sources.push_back(static_cast<std::int32_t>(v));
    }
    m_from_root = SurfaceDistance(points, m_triangles, sources);
    for (double& d : m_from_root) d = d < kInfinity ? d : 0.0;
    m_length = *std::ranges::max_element(m_from_root);

    std::vector<char> peak(points.size(), 1);
    for (const Tri& t : m_triangles) {
        for (std::size_t k = 0; k < 3; ++k) {
            if (m_from_root[U(t[k])] < std::max(m_from_root[U(t[(k + 1) % 3])], m_from_root[U(t[(k + 2) % 3])])) peak[U(t[k])] = 0;
        }
    }
    std::vector<std::int32_t> order;
    for (std::size_t v = 0; v < points.size(); ++v) {
        if (peak[v] && m_from_root[v] >= 0.55 * m_length) order.push_back(static_cast<std::int32_t>(v));
    }
    std::ranges::stable_sort(order, [&](std::int32_t a, std::int32_t b) { return m_from_root[U(a)] > m_from_root[U(b)]; });
    std::vector<std::int32_t> tips;
    for (const std::int32_t v : order) {
        const bool apart = std::ranges::all_of(tips, [&](std::int32_t tip) { return Length(points[U(v)] - points[U(tip)]) > 0.38 * m_length; });
        if (apart) tips.push_back(v);
    }
    m_tips = tips.size();
    m_to_tip = SurfaceDistance(points, m_triangles, tips);
    for (double& d : m_to_tip) d = d < kInfinity ? d : m_length;

    // The centre line: the middle of the points of each step along the piece, smoothed.
    std::array<Vec3, kSteps + 1> sum{};
    std::array<double, kSteps + 1> weight{};
    for (const Tri& t : m_triangles) {
        const Vec3 a = points[U(t[0])], b = points[U(t[1])], c = points[U(t[2])];
        const double area = Length(Cross(b - a, c - a)), along = (m_from_root[U(t[0])] + m_from_root[U(t[1])] + m_from_root[U(t[2])]) / 3.0;
        const auto step = static_cast<std::size_t>(std::lround(m_length > 0.0 ? std::min(along / m_length, 1.0) * kSteps : 0.0));
        sum[step] = sum[step] + (a + b + c) * (area / 3.0);
        weight[step] += area;
    }
    std::size_t seen = 0;
    while (seen < kSteps && !(weight[seen] > 0.0)) ++seen;
    for (std::size_t s = 0; s <= kSteps; ++s) {
        if (weight[s] > 0.0) seen = s;
        m_centre[s] = weight[seen] > 0.0 ? sum[seen] * (1.0 / weight[seen]) : points[0];
    }
    for (int pass = 0; pass < 4; ++pass) {
        const auto before = m_centre;
        for (std::size_t s = 1; s < kSteps; ++s) m_centre[s] = (before[s - 1] + before[s] * 2.0 + before[s + 1]) * 0.25;
    }
    Vec3 forward{0.0, 0.0, 1.0}, right{};
    for (std::size_t s = 0; s <= kSteps; ++s) {
        const Vec3 step = Unit(m_centre[std::min(s + 1, kSteps)] - m_centre[s > 0 ? s - 1 : 0]);
        if (Length(step) > 0.0) forward = step;
        if (s == 0) right = std::abs(forward.x) < 0.8 ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0};
        right = Unit(right - forward * Dot(right, forward));
        if (!(Length(right) > 0.0)) right = Unit(Cross(forward, std::abs(forward.x) < 0.8 ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0}));
        m_right[s] = right;
        m_up[s] = Cross(forward, right);
    }
}

Strand::Place Strand::At(std::size_t index, std::array<double, 3> w) const {
    for (int level = 0; level < m_levels; ++level) {
        index *= 4;
        if (w[0] >= 0.5) {
            w = {2.0 * w[0] - 1.0, 2.0 * w[1], 2.0 * w[2]};
        } else if (w[1] >= 0.5) {
            index += 1;
            w = {2.0 * w[0], 2.0 * w[1] - 1.0, 2.0 * w[2]};
        } else if (w[2] >= 0.5) {
            index += 2;
            w = {2.0 * w[0], 2.0 * w[1], 2.0 * w[2] - 1.0};
        } else {
            index += 3;  // corners ab, bc, ca
            w = {1.0 - 2.0 * w[2], 1.0 - 2.0 * w[0], 1.0 - 2.0 * w[1]};
        }
    }
    const Tri& t = m_triangles[index];
    Place out;
    for (std::size_t k = 0; k < 3; ++k) {
        out.from_root += w[k] * m_from_root[U(t[k])];
        out.to_tip += w[k] * m_to_tip[U(t[k])];
    }
    return out;
}

Vec3 Strand::Unrolled(Vec3 point, double from_root) const {
    const double at = m_length > 0.0 ? std::clamp(from_root / m_length, 0.0, 1.0) * kSteps : 0.0;
    const auto step = std::min(static_cast<std::size_t>(at), kSteps - 1);
    const double part = at - static_cast<double>(step);
    const auto between = [&](const std::array<Vec3, kSteps + 1>& line) { return line[step] * (1.0 - part) + line[step + 1] * part; };
    const Vec3 away = point - between(m_centre);
    return {Dot(away, between(m_right)), Dot(away, between(m_up)), from_root};
}

}  // namespace uzp::surface
