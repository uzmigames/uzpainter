#include "surface/relief.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace uzp::surface {

namespace {

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }
using Columns = std::vector<Vec3>;

Vec3 Times(Vec3 a, Vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
Vec3 Over(Vec3 a, Vec3 b) { return {b.x != 0.0 ? a.x / b.x : 0.0, b.y != 0.0 ? a.y / b.y : 0.0, b.z != 0.0 ? a.z / b.z : 0.0}; }

/// The sum of `at` over [0, count) in ranges of one length: the same on any number of threads.
template <class At>
Vec3 Sum(std::size_t count, const At& at) {
    constexpr std::size_t kRange = 1 << 15;
    std::vector<Vec3> parts((count + kRange - 1) / kRange);
    ForRanges(parts.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t part = first; part < last; ++part) {
            for (std::size_t i = part * kRange; i < std::min(count, (part + 1) * kRange); ++i) parts[part] = parts[part] + at(i);
        }
    });
    Vec3 out;
    for (const Vec3& part : parts) out = out + part;
    return out;
}

}  // namespace

/// The mesh for diffusion: the area around each point, and the cotangent weight of each of its edges (Pinkall and
/// Polthier, Computing discrete minimal surfaces, 1993).
struct High::Graph {
    std::vector<double> area;
    std::vector<Vec3> normal;                  ///< unit, by the area of the triangles around
    std::vector<std::size_t> first;            ///< per point, its first edge; one more at the end
    std::vector<std::pair<std::int32_t, float>> edges;

    explicit Graph(const Shell& shell);

    /// The values x with (area + reach W) x = sums, W the weights' Laplacian: `sums` over the areas, diffused by one
    /// step of `reach` square centimetres. Conjugate gradients from `x`, scaled by the diagonal.
    void Diffuse(const Columns& sums, double reach, Columns& x) const {
        const std::size_t count = area.size();
        std::vector<double> diagonal(count);
        const auto apply = [&](const Columns& in, Columns& out) {
            ForRanges(count, [&](std::size_t from, std::size_t to) {
                for (std::size_t i = from; i < to; ++i) {
                    Vec3 around;
                    for (std::size_t e = first[i]; e < first[i + 1]; ++e) around = around + in[U(edges[e].first)] * edges[e].second;
                    out[i] = in[i] * diagonal[i] - around * reach;
                }
            });
        };
        for (std::size_t i = 0; i < count; ++i) {
            double weights = 0.0;
            for (std::size_t e = first[i]; e < first[i + 1]; ++e) weights += edges[e].second;
            diagonal[i] = area[i] + reach * weights;
        }
        Columns residual(count), scaled(count), way(count), moved(count);
        apply(x, moved);
        const auto scale = [&](std::size_t i) { return diagonal[i] > 0.0 ? residual[i] * (1.0 / diagonal[i]) : Vec3{}; };
        for (std::size_t i = 0; i < count; ++i) {
            residual[i] = sums[i] - moved[i];
            way[i] = scaled[i] = scale(i);
        }
        Vec3 left = Sum(count, [&](std::size_t i) { return Times(residual[i], scaled[i]); });
        const Vec3 start = left;
        constexpr int kMost = 2000;
        constexpr double kEnough = 1e-6;  // of the square
        for (int step = 0; step < kMost && (left.x > kEnough * start.x || left.y > kEnough * start.y || left.z > kEnough * start.z); ++step) {
            apply(way, moved);
            const Vec3 far = Over(left, Sum(count, [&](std::size_t i) { return Times(way[i], moved[i]); }));
            ForRanges(count, [&](std::size_t from, std::size_t to) {
                for (std::size_t i = from; i < to; ++i) {
                    x[i] = x[i] + Times(way[i], far);
                    residual[i] = residual[i] - Times(moved[i], far);
                    scaled[i] = scale(i);
                }
            });
            const Vec3 now = Sum(count, [&](std::size_t i) { return Times(residual[i], scaled[i]); }), turn = Over(now, left);
            ForRanges(count, [&](std::size_t from, std::size_t to) {
                for (std::size_t i = from; i < to; ++i) way[i] = scaled[i] + Times(way[i], turn);
            });
            left = now;
        }
    }
};

High::Graph::Graph(const Shell& shell) : area(shell.points.size()), normal(shell.points.size()), first(shell.points.size() + 1) {
    std::vector<std::array<float, 3>> cotangents(shell.triangles.size());  // half of it, of the angle at each corner
    for (std::size_t t = 0; t < shell.triangles.size(); ++t) {
        const Tri& corners = shell.triangles[t];
        std::array<Vec3, 3> p{};
        for (std::size_t k = 0; k < 3; ++k) p[k] = shell.points[U(corners[k])];
        const Vec3 face = Cross(p[1] - p[0], p[2] - p[0]);
        const double twice = Length(face);
        for (std::size_t k = 0; k < 3; ++k) {
            const Vec3 a = p[(k + 1) % 3] - p[k], b = p[(k + 2) % 3] - p[k];
            cotangents[t][k] = twice > 0.0 ? static_cast<float>(std::clamp(0.5 * Dot(a, b) / twice, -50.0, 50.0)) : 0.0f;
            area[U(corners[k])] += twice / 6.0;
            normal[U(corners[k])] = normal[U(corners[k])] + face;
            first[U(corners[k]) + 1] += 2;
        }
    }
    for (Vec3& n : normal) n = Unit(n);
    for (std::size_t i = 1; i < first.size(); ++i) first[i] += first[i - 1];
    edges.resize(first.back());
    std::vector<std::size_t> next(first.begin(), first.end() - 1);
    for (std::size_t t = 0; t < shell.triangles.size(); ++t) {
        const Tri& corners = shell.triangles[t];
        for (std::size_t k = 0; k < 3; ++k) {
            for (const std::size_t other : {(k + 1) % 3, (k + 2) % 3}) edges[next[U(corners[k])]++] = {corners[other], cotangents[t][3 - k - other]};
        }
    }
    // An edge has a part of its weight from each triangle on it.
    std::vector<std::size_t> size(area.size());
    ForRanges(area.size(), [&](std::size_t from, std::size_t to) {
        for (std::size_t i = from; i < to; ++i) {
            const auto begin = edges.begin() + static_cast<std::ptrdiff_t>(first[i]), end = edges.begin() + static_cast<std::ptrdiff_t>(first[i + 1]);
            std::sort(begin, end);
            auto to_edge = begin;
            for (auto e = begin; e != end;) {
                std::pair<std::int32_t, float> edge{e->first, 0.0f};
                for (; e != end && e->first == edge.first; ++e) edge.second += e->second;
                edge.second = std::max(edge.second, 0.0f);  // a weight below zero would push a point away
                if (edge.first != static_cast<std::int32_t>(i)) *to_edge++ = edge;
            }
            size[i] = static_cast<std::size_t>(to_edge - begin);
        }
    });
    std::size_t kept = 0;
    for (std::size_t i = 0; i < area.size(); ++i) {
        const std::size_t from = first[i];
        first[i] = kept;
        std::copy_n(edges.begin() + static_cast<std::ptrdiff_t>(from), size[i], edges.begin() + static_cast<std::ptrdiff_t>(kept));
        kept += size[i];
    }
    first.back() = kept;
    edges.resize(kept);
    edges.shrink_to_fit();
}

High::High(Shell shell) : m_shell(std::move(shell)), m_graph(std::make_unique<Graph>(m_shell)) {
    std::vector<std::array<Vec3, 3>> triangles(m_shell.triangles.size());
    for (std::size_t t = 0; t < triangles.size(); ++t) {
        for (std::size_t k = 0; k < 3; ++k) triangles[t][k] = m_shell.points[U(m_shell.triangles[t][k])];
    }
    m_nearest = std::make_unique<NearestPoint>(std::move(triangles));
}
High::~High() = default;

High::Place High::Under(Vec3 point, Vec3 normal) const {
    NearestPoint::Hit hit = m_nearest->Find(point, 1e18, [&](std::int32_t t) {
        const Tri& corners = m_shell.triangles[U(t)];
        const Vec3 a = m_shell.points[U(corners[0])];
        return Dot(Cross(m_shell.points[U(corners[1])] - a, m_shell.points[U(corners[2])] - a), normal) > 0.0;
    });
    if (hit.triangle < 0) hit = m_nearest->Find(point, 1e18);
    return {hit.triangle, {static_cast<float>(hit.weights[0]), static_cast<float>(hit.weights[1]), static_cast<float>(hit.weights[2])}};
}

const std::vector<float>& High::Relief(double size) {
    const auto [found, added] = m_relief.try_emplace(size);
    if (!added) return found->second;
    const std::size_t count = m_shell.points.size();
    Columns sums(count), smooth = m_shell.points;
    for (std::size_t i = 0; i < count; ++i) sums[i] = m_shell.points[i] * m_graph->area[i];
    m_graph->Diffuse(sums, size * size / 2.0, smooth);
    std::vector<float>& out = found->second;
    out.resize(count);
    for (std::size_t i = 0; i < count; ++i) out[i] = static_cast<float>(Dot(m_shell.points[i] - smooth[i], m_graph->normal[i]));
    return out;
}

double High::At(const std::vector<float>& values, const Place& place) const {
    const Tri& corners = m_shell.triangles[U(place.triangle)];
    double out = 0.0;
    for (std::size_t k = 0; k < 3; ++k) out += double{place.weights[k]} * values[U(corners[k])];
    return out;
}

void High::FindFolds(double size) {
    const auto [found, added] = m_folds.try_emplace(size);
    if (!added) return;
    const std::vector<float>& relief = Relief(size);
    const std::size_t count = m_shell.points.size();
    Columns squares(count), products(count);
    for (const Tri& corners : m_shell.triangles) {
        std::array<Vec3, 3> p{};
        for (std::size_t k = 0; k < 3; ++k) p[k] = m_shell.points[U(corners[k])];
        const Vec3 face = Cross(p[1] - p[0], p[2] - p[0]);
        const double twice = Length(face);
        if (!(twice > 0.0)) continue;
        Vec3 slope;  // of the relief over the triangle
        for (std::size_t k = 0; k < 3; ++k) slope = slope + Cross(face, p[(k + 2) % 3] - p[(k + 1) % 3]) * (relief[U(corners[k])] / (twice * twice));
        const double part = twice / 6.0;
        for (const std::int32_t corner : corners) {
            squares[U(corner)] = squares[U(corner)] + Times(slope, slope) * part;
            products[U(corner)] = products[U(corner)] + Vec3{slope.x * slope.y, slope.x * slope.z, slope.y * slope.z} * part;
        }
    }
    found->second.resize(count);
    for (Columns* each : {&squares, &products}) {
        Columns smooth(count);
        for (std::size_t i = 0; i < count; ++i) smooth[i] = m_graph->area[i] > 0.0 ? (*each)[i] * (1.0 / m_graph->area[i]) : Vec3{};
        m_graph->Diffuse(*each, size * size / 2.0, smooth);
        const std::size_t at = each == &squares ? 0 : 3;
        for (std::size_t i = 0; i < count; ++i) {
            found->second[i][at] = static_cast<float>(smooth[i].x);
            found->second[i][at + 1] = static_cast<float>(smooth[i].y);
            found->second[i][at + 2] = static_cast<float>(smooth[i].z);
        }
    }
}

High::Way High::WayAt(double size, const Place& place, Vec3 normal) const {
    const std::vector<Slopes>& folds = m_folds.at(size);
    std::array<double, 6> s{};
    const Tri& corners = m_shell.triangles[U(place.triangle)];
    for (std::size_t k = 0; k < 3; ++k) {
        for (std::size_t c = 0; c < 6; ++c) s[c] += double{place.weights[k]} * folds[U(corners[k])][c];
    }
    const Vec3 u = Unit(Cross(normal, std::abs(normal.x) < 0.6 ? Vec3{1, 0, 0} : Vec3{0, 1, 0})), v = Cross(normal, u);
    const auto times = [&](Vec3 a) { return Vec3{s[0] * a.x + s[3] * a.y + s[4] * a.z, s[3] * a.x + s[1] * a.y + s[5] * a.z, s[4] * a.x + s[5] * a.y + s[2] * a.z}; };
    const double uu = Dot(u, times(u)), vv = Dot(v, times(v)), uv = Dot(u, times(v)), both = uu + vv;
    const double apart = std::hypot(uu - vv, 2.0 * uv);
    // The steepest way is at `turn`; the fold runs across it.
    const double turn = 0.5 * std::atan2(2.0 * uv, uu - vv);
    return {v * std::cos(turn) - u * std::sin(turn), both > 0.0 ? std::clamp(apart / both, 0.0, 1.0) : 0.0};
}

}  // namespace uzp::surface
