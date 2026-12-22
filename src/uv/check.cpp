#include "uv/check.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>

#include "uv/flatten.h"

namespace uzp::uv {

namespace {

constexpr double kNoArea = 1e-12;  // of the sheet

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }

double AreaOf(const std::array<Vec2, 3>& t) { return Cross(t[1] - t[0], t[2] - t[0]) / 2.0; }

/// The area two triangles share.
double Common(const std::array<Vec2, 3>& a, const std::array<Vec2, 3>& b) {
    std::array<Vec2, 9> now{a[0], a[1], a[2]}, next;
    std::size_t count = 3;
    const double turn = AreaOf(b) >= 0.0 ? 1.0 : -1.0;
    for (std::size_t k = 0; k < 3 && count > 0; ++k) {
        const Vec2 from = b[k], along = b[(k + 1) % 3] - from;
        std::size_t kept = 0;
        Vec2 last = now[count - 1];
        double before = turn * Cross(along, last - from);
        for (std::size_t i = 0; i < count; ++i) {
            const Vec2 p = now[i];
            const double here = turn * Cross(along, p - from);
            if ((here >= 0.0) != (before >= 0.0)) next[kept++] = last + (p - last) * (before / (before - here));
            if (here >= 0.0) next[kept++] = p;
            last = p;
            before = here;
        }
        now = next;
        count = kept;
    }
    double sum = 0.0;
    for (std::size_t i = 2; i < count; ++i) sum += Cross(now[i - 1] - now[0], now[i] - now[0]);
    return std::fabs(sum) / 2.0;
}

struct Segment {
    Vec2 a, b;
    std::int32_t island;
};

double PointToSegment(Vec2 p, const Segment& s) {
    const Vec2 d = s.b - s.a;
    const double t = std::clamp(Dot(p - s.a, d) / std::max(Dot(d, d), 1e-300), 0.0, 1.0);
    return Length(p - s.a - d * t);
}

double Apart(const Segment& s, const Segment& t) {
    return std::min({PointToSegment(s.a, t), PointToSegment(s.b, t), PointToSegment(t.a, s), PointToSegment(t.b, s)});
}

/// The smallest distance between two segments of different islands, at most `most`.
double SmallestGap(const std::vector<Segment>& segments, double most) {
    double best = most;
    constexpr int kSide = 256;
    // Growing rings would be exact at any distance; a grid as coarse as the answer needs is enough.
    for (int side = kSide; side >= 1; side /= 2) {
        std::vector<std::vector<std::int32_t>> cells(static_cast<std::size_t>(side * side));
        const auto cell = [&](double v) { return std::clamp(static_cast<int>(std::floor(v * side)), 0, side - 1); };
        const double reach = std::min(best, 1.0 / side);
        std::vector<std::int32_t> seen(segments.size(), -1);
        for (std::size_t i = 0; i < segments.size(); ++i) {
            const Segment& s = segments[i];
            const int x0 = cell(std::min(s.a.x, s.b.x) - reach), x1 = cell(std::max(s.a.x, s.b.x) + reach);
            const int y0 = cell(std::min(s.a.y, s.b.y) - reach), y1 = cell(std::max(s.a.y, s.b.y) + reach);
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    for (const std::int32_t j : cells[static_cast<std::size_t>(y * side + x)]) {
                        if (seen[U(j)] == static_cast<std::int32_t>(i) || segments[U(j)].island == s.island) continue;
                        seen[U(j)] = static_cast<std::int32_t>(i);
                        best = std::min(best, Apart(s, segments[U(j)]));
                    }
                }
            }
            const int u0 = cell(std::min(s.a.x, s.b.x)), u1 = cell(std::max(s.a.x, s.b.x));
            const int v0 = cell(std::min(s.a.y, s.b.y)), v1 = cell(std::max(s.a.y, s.b.y));
            for (int y = v0; y <= v1; ++y) {
                for (int x = u0; x <= u1; ++x) cells[static_cast<std::size_t>(y * side + x)].push_back(static_cast<std::int32_t>(i));
            }
        }
        if (best <= 1.0 / side) return best;  // nothing nearer lies beyond the reach
    }
    return best;
}

}  // namespace

CheckResult Check(const CheckInput& input) {
    CheckResult out;
    const std::size_t count = input.triangles.size();
    out.triangles = count;
    // Islands: triangles joined by an edge whose ends are the same points at the same place.
    struct End {
        std::int32_t point;
        double x, y;
        auto operator<=>(const End&) const = default;
    };
    std::map<std::pair<End, End>, std::vector<std::int32_t>> edges;
    for (std::size_t f = 0; f < count; ++f) {
        for (std::size_t k = 0; k < 3; ++k) {
            const std::size_t l = (k + 1) % 3;
            End a{input.triangles[f][k], input.uv[f][k].x, input.uv[f][k].y};
            End b{input.triangles[f][l], input.uv[f][l].x, input.uv[f][l].y};
            if (b < a) std::swap(a, b);
            edges[{a, b}].push_back(static_cast<std::int32_t>(f));
        }
    }
    std::vector<std::int32_t> parent(count);
    std::iota(parent.begin(), parent.end(), 0);
    const auto find = [&](std::int32_t i) {
        while (parent[U(i)] != i) i = parent[U(i)] = parent[U(parent[U(i)])];
        return i;
    };
    for (const auto& [edge, faces] : edges) {
        for (std::size_t i = 1; i < faces.size(); ++i) {
            const std::int32_t a = find(faces[0]), b = find(faces[i]);
            parent[U(std::max(a, b))] = std::min(a, b);
        }
    }
    out.island.assign(count, -1);
    for (std::size_t f = 0; f < count; ++f) {
        const std::size_t root = U(find(static_cast<std::int32_t>(f)));
        if (out.island[root] < 0) out.island[root] = static_cast<std::int32_t>(out.islands++);
        out.island[f] = out.island[root];
    }
    std::vector<Segment> segments;
    for (const auto& [edge, faces] : edges) {
        if (faces.size() == 1) {
            segments.push_back({{edge.first.x, edge.first.y}, {edge.second.x, edge.second.y}, out.island[U(faces[0])]});
        }
    }
    out.gap = SmallestGap(segments, 1.0) * input.sheet;

    double low = 1.0, high = 0.0, area = 0.0, over = 0.0;
    std::vector<double> weight(count), density(count);
    out.ratio.resize(count);
    for (std::size_t f = 0; f < count; ++f) {
        const auto& t = input.uv[f];
        const double flat = AreaOf(t);
        if (std::fabs(flat) < kNoArea) {
            ++out.empty;
        } else if (flat < 0.0) {
            ++out.flipped;
        }
        bool outside = false;
        for (const Vec2 p : t) {
            low = std::min({low, p.x, p.y});
            high = std::max({high, p.x, p.y});
            outside |= p.x < -1e-7 || p.y < -1e-7 || p.x > 1.0 + 1e-7 || p.y > 1.0 + 1e-7;
        }
        out.outside += outside;
        out.used += std::fabs(flat);
        const Vec3 origin = input.points[U(input.triangles[f][0])];
        const Vec3 x = input.points[U(input.triangles[f][1])] - origin, y = input.points[U(input.triangles[f][2])] - origin;
        const double solid = Length(Cross(x, y)) / 2.0;
        if (!(solid > 0.0) || flat == 0.0) continue;
        const double base = Length(x), along = Dot(x, y) / base, height = 2.0 * solid / base;
        const Vec2 p = t[1] - t[0], q = t[2] - t[0];
        const Vec2 u = p * (1.0 / base), v = (q - p * (along / base)) * (1.0 / height);
        const double norm = Dot(u, u) + Dot(v, v), det = std::fabs(Cross(u, v));
        const double sum = std::sqrt(norm + 2.0 * det), difference = std::sqrt(std::max(norm - 2.0 * det, 0.0));
        out.ratio[f] = (sum + difference) * (sum + difference) / (4.0 * det);
        weight[f] = solid;
        density[f] = std::sqrt(std::fabs(flat) / solid) * input.sheet / 100.0;
        area += solid;
        if (out.ratio[f] > 2.0) over += solid;
    }
    out.border = std::min(low, 1.0 - high) * input.sheet;
    constexpr std::array<double, 4> kStretch{0.5, 0.9, 0.95, 0.99};
    constexpr std::array<double, 3> kDensity{0.1, 0.5, 0.9};
    for (std::size_t i = 0; i < 4; ++i) out.stretch[i] = WeightedQuantile(out.ratio, weight, kStretch[i]);
    for (std::size_t i = 0; i < 3; ++i) out.density[i] = WeightedQuantile(density, weight, kDensity[i]);
    out.over_two = area > 0.0 ? over / area : 0.0;

    // Overlaps: every pair of triangles that meets a common cell, once, clipped against each other.
    constexpr int kSide = 512;
    const auto cell = [](double v) { return std::clamp(static_cast<int>(std::floor(v * kSide)), 0, kSide - 1); };
    struct Box {
        Vec2 low, high;
    };
    std::vector<Box> box(count);
    std::vector<std::vector<std::int32_t>> cells(static_cast<std::size_t>(kSide * kSide));
    for (std::size_t f = 0; f < count; ++f) {
        const auto& t = input.uv[f];
        box[f] = {{std::min({t[0].x, t[1].x, t[2].x}), std::min({t[0].y, t[1].y, t[2].y})},
                  {std::max({t[0].x, t[1].x, t[2].x}), std::max({t[0].y, t[1].y, t[2].y})}};
        for (int y = cell(box[f].low.y); y <= cell(box[f].high.y); ++y) {
            for (int x = cell(box[f].low.x); x <= cell(box[f].high.x); ++x) {
                cells[static_cast<std::size_t>(y * kSide + x)].push_back(static_cast<std::int32_t>(f));
            }
        }
    }
    for (int y = 0; y < kSide; ++y) {
        for (int x = 0; x < kSide; ++x) {
            const std::vector<std::int32_t>& here = cells[static_cast<std::size_t>(y * kSide + x)];
            for (std::size_t i = 0; i < here.size(); ++i) {
                for (std::size_t j = i + 1; j < here.size(); ++j) {
                    const Box &a = box[U(here[i])], &b = box[U(here[j])];
                    const Vec2 from{std::max(a.low.x, b.low.x), std::max(a.low.y, b.low.y)};
                    // The cell of the lower corner of the common box has the pair to itself.
                    if (cell(from.x) != x || cell(from.y) != y) continue;
                    if (std::min(a.high.x, b.high.x) - from.x <= kNoArea || std::min(a.high.y, b.high.y) - from.y <= kNoArea) continue;
                    if (Common(input.uv[U(here[i])], input.uv[U(here[j])]) <= kNoArea) continue;
                    ++out.overlapping_pairs;
                    if (out.overlap_samples.size() < 10) out.overlap_samples.push_back({here[i], here[j]});
                }
            }
        }
    }
    return out;
}

}  // namespace uzp::uv
