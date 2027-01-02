#include "surface/relax.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <utility>

#include "uv/flatten.h"
#include "uv/sparse_solver.h"

namespace uzp::surface {

namespace {

using uv::Tri;
using uv::Vec2;
using uv::Vec3;

constexpr int kRounds = 40;
constexpr int kPasses = 2;
constexpr double kLeastWeight = 0.05;  ///< of an edge, a cotangent: an obtuse triangle would push its edge apart
constexpr double kMostCotangent = 60;  ///< one degree: a thinner triangle says nothing of the way a thread runs
constexpr double kMostCurve = 0.1;     ///< of the length of an edge

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }

/// The cotangent of each corner of a triangle.
std::array<double, 3> Cotangents(const uv::Piece& panel, const Tri& tri) {
    std::array<double, 3> out{};
    for (std::size_t k = 0; k < 3; ++k) {
        const Vec3 at = panel.points[U(tri[k])], a = panel.points[U(tri[(k + 1) % 3])] - at, b = panel.points[U(tri[(k + 2) % 3])] - at;
        const double twice = Length(Cross(a, b));
        out[k] = twice > 0.0 ? Dot(a, b) / twice : 1e9;
    }
    return out;
}

/// Two triangles on an edge, and how much the slope of a value over them jumps there: the sum of `by` times its four
/// corners is the jump times the length of the edge. It is 0 for a value that is even over both, folded as they are.
struct Hinge {
    std::array<std::int32_t, 4> point{};
    std::array<double, 4> by{};
    double area = 0.0;
};

std::vector<Hinge> Hinges(const uv::Piece& panel, const uv::Topology& topology) {
    std::vector<Hinge> out;
    for (const uv::Edge& edge : topology.edges) {
        if (edge.border()) continue;
        Hinge hinge;
        hinge.point[0] = edge.a, hinge.point[1] = edge.b;
        bool thin = false;
        for (std::size_t side = 0; side < 2; ++side) {
            const Tri& tri = panel.triangles[U(edge.face[side])];
            const std::array<double, 3> cot = Cotangents(panel, tri);
            double at_a = 0.0, at_b = 0.0;
            for (std::size_t k = 0; k < 3; ++k) {
                thin = thin || std::abs(cot[k]) > kMostCotangent;
                if (tri[k] == edge.a) at_a = cot[k];
                else if (tri[k] == edge.b) at_b = cot[k];
                else hinge.point[2 + side] = tri[k];
            }
            hinge.by[0] += at_b, hinge.by[1] += at_a, hinge.by[2 + side] = -(at_a + at_b);
            hinge.area += uv::Area(panel, U(edge.face[side]));
        }
        if (!thin && hinge.area > 0.0) out.push_back(hinge);
    }
    return out;
}

/// A matrix over the points of a panel, the same for each coordinate.
class Matrix {
public:
    explicit Matrix(std::size_t points) : diagonal_(points) {}

    void Add(std::int32_t i, std::int32_t j, double value) {
        if (i == j) diagonal_[U(i)] += value;
        else if (i < j) off_[{i, j}] += value;
    }
    /// The bending of a value over the panel, squared.
    void Bend(const std::vector<Hinge>& hinges, double by) {
        for (const Hinge& hinge : hinges) {
            for (std::size_t r = 0; r < 4; ++r) {
                for (std::size_t c = 0; c < 4; ++c) Add(hinge.point[r], hinge.point[c], 3.0 * by / hinge.area * hinge.by[r] * hinge.by[c]);
            }
        }
    }
    [[nodiscard]] double At(std::size_t i) const { return diagonal_[i]; }
    [[nodiscard]] bool Factor(const uv::Piece& panel) {
        std::vector<std::pair<std::int32_t, std::int32_t>> pairs;
        std::vector<uv::Block> blocks, pivots;
        for (const auto& [pair, value] : off_) pairs.push_back(pair), blocks.push_back({value, 0.0, 0.0, value});
        for (const double value : diagonal_) pivots.push_back({value, 0.0, 0.0, value});
        solver_.Analyze(diagonal_.size(), pairs, uv::DissectionOrder(panel.points, pairs));
        return solver_.Factor(pivots, blocks);
    }
    void Solve(std::vector<Vec2>& values) { solver_.Solve(values); }

private:
    std::map<std::pair<std::int32_t, std::int32_t>, double> off_;
    std::vector<double> diagonal_;
    uv::BlockCholesky solver_;
};

}  // namespace

uv::Piece Ironed(const uv::Piece& panel, double even) {
    const std::size_t n = panel.points.size();
    if (!(even > 0.0) || n < 4) return panel;
    std::vector<double> area(n);
    for (std::size_t f = 0; f < panel.triangles.size(); ++f) {
        for (const std::int32_t p : panel.triangles[f]) area[U(p)] += uv::Area(panel, f) / 3.0;
    }
    Matrix matrix(n);
    for (std::size_t i = 0; i < n; ++i) matrix.Add(static_cast<std::int32_t>(i), static_cast<std::int32_t>(i), std::max(area[i], 1e-12));
    // A wave as long as `even` is halved by this, and one of half that length is a seventeenth.
    matrix.Bend(Hinges(panel, uv::BuildTopology(panel)), std::pow(even / (2.0 * std::numbers::pi), 4.0));
    if (!matrix.Factor(panel)) return panel;
    uv::Piece out = panel;
    for (Vec3& p : out.points) p = {};
    for (int pass = 0; pass < kPasses; ++pass) {  // again for what is left, or a sleeve would become thinner
        std::vector<Vec2> plan(n), depth(n);
        for (std::size_t i = 0; i < n; ++i) {
            const Vec3 left = (panel.points[i] - out.points[i]) * std::max(area[i], 1e-12);
            plan[i] = {left.x, left.y}, depth[i] = {left.z, 0.0};
        }
        matrix.Solve(plan), matrix.Solve(depth);
        for (std::size_t i = 0; i < n; ++i) out.points[i] = out.points[i] + Vec3{plan[i].x, plan[i].y, depth[i].x};
    }
    return out;
}

void Relax(const uv::Piece& panel, std::vector<Vec2>& flat, double even) {
    const std::size_t n = panel.points.size();
    if (n < 4) return;
    const uv::Topology topology = uv::BuildTopology(panel);

    // Every triangle in a plane of its own, in its true size, and the weight of its edges.
    std::vector<std::array<Vec2, 3>> own(panel.triangles.size());
    std::vector<std::array<double, 3>> weight(panel.triangles.size());  // of the edge from corner k
    for (std::size_t f = 0; f < own.size(); ++f) {
        const Tri& tri = panel.triangles[f];
        const Vec3 a = panel.points[U(tri[1])] - panel.points[U(tri[0])], b = panel.points[U(tri[2])] - panel.points[U(tri[0])];
        const double long_a = Length(a);
        if (long_a > 0.0) own[f] = {Vec2{}, Vec2{long_a, 0.0}, Vec2{Dot(a, b) / long_a, Length(Cross(a, b)) / long_a}};
        const std::array<double, 3> cot = Cotangents(panel, tri);
        for (std::size_t k = 0; k < 3; ++k) weight[f][k] = 0.5 * std::clamp(cot[(k + 2) % 3], kLeastWeight, kMostCotangent);
    }

    Matrix matrix(n);
    for (std::size_t f = 0; f < own.size(); ++f) {
        for (std::size_t k = 0; k < 3; ++k) {
            const std::int32_t i = panel.triangles[f][k], j = panel.triangles[f][(k + 1) % 3];
            matrix.Add(i, i, weight[f][k]), matrix.Add(j, j, weight[f][k]), matrix.Add(std::min(i, j), std::max(i, j), -weight[f][k]);
        }
    }
    if (even > 0.0) matrix.Bend(Hinges(panel, topology), even * even / (4.0 * std::numbers::pi * std::numbers::pi));
    // Held a little where it lies, or nothing would say where the panel is.
    std::vector<double> held(n);
    for (std::size_t i = 0; i < n; ++i) held[i] = 1e-7 * matrix.At(i), matrix.Add(static_cast<std::int32_t>(i), static_cast<std::int32_t>(i), held[i]);
    if (!matrix.Factor(panel)) return;  // as the UV has it

    for (int round = 0; round < kRounds; ++round) {
        std::vector<Vec2> next(n);
        for (std::size_t i = 0; i < n; ++i) next[i] = flat[i] * held[i];
        for (std::size_t f = 0; f < own.size(); ++f) {
            const Tri& tri = panel.triangles[f];
            double along = 0.0, across = 0.0;
            for (std::size_t k = 0; k < 3; ++k) {
                const Vec2 a = own[f][(k + 1) % 3] - own[f][k], b = flat[U(tri[(k + 1) % 3])] - flat[U(tri[k])];
                along += weight[f][k] * Dot(a, b), across += weight[f][k] * Cross(a, b);
            }
            const double size = std::hypot(along, across);
            if (!(size > 0.0)) continue;
            along /= size, across /= size;
            for (std::size_t k = 0; k < 3; ++k) {
                const Vec2 a = (own[f][(k + 1) % 3] - own[f][k]) * weight[f][k], turned{a.x * along - a.y * across, a.x * across + a.y * along};
                next[U(tri[k])] = next[U(tri[k])] - turned, next[U(tri[(k + 1) % 3])] = next[U(tri[(k + 1) % 3])] + turned;
            }
        }
        matrix.Solve(next);
        flat = std::move(next);
    }
}

std::vector<std::array<Vec2, 3>> Curves(const uv::Piece& panel, const std::vector<Vec2>& flat) {
    std::vector<std::array<Vec2, 3>> out(panel.triangles.size());
    std::vector<Vec3> normal(panel.points.size()), across(panel.points.size()), up(panel.points.size());
    std::vector<double> area(panel.points.size());
    const auto unit = [](Vec3 v) { const double length = Length(v); return length > 0.0 ? v * (1.0 / length) : v; };
    for (std::size_t f = 0; f < panel.triangles.size(); ++f) {
        const Vec3 facing = uv::Normal(panel, f) * uv::Area(panel, f);
        for (const std::int32_t p : panel.triangles[f]) normal[U(p)] = normal[U(p)] + facing;
    }
    for (Vec3& n : normal) n = unit(n);
    // `v` of the plane across `from`, laid over into the plane across `to` the shortest way.
    const auto over = [](Vec3 v, Vec3 from, Vec3 to) {
        const Vec3 axis = Cross(from, to);
        const double cosine = Dot(from, to);
        return cosine > -0.99 ? v * cosine + Cross(axis, v) + axis * (Dot(axis, v) / (1.0 + cosine)) : v;
    };
    for (std::size_t f = 0; f < panel.triangles.size(); ++f) {
        const Tri& tri = panel.triangles[f];
        const double size = uv::Area(panel, f);
        if (!(size > 0.0)) continue;
        const Vec3 facing = uv::Normal(panel, f);
        Vec3 x, y;  // how the two ways of the plane grow over the triangle
        for (std::size_t k = 0; k < 3; ++k) {
            const Vec3 grow = Cross(facing, panel.points[U(tri[(k + 2) % 3])] - panel.points[U(tri[(k + 1) % 3])]) * (0.5 / size);
            x = x + grow * flat[U(tri[k])].x, y = y + grow * flat[U(tri[k])].y;
        }
        for (const std::int32_t p : tri) {
            across[U(p)] = across[U(p)] + over(x, facing, normal[U(p)]) * size, up[U(p)] = up[U(p)] + over(y, facing, normal[U(p)]) * size;
            area[U(p)] += size;
        }
    }
    for (const uv::Edge& edge : uv::BuildTopology(panel).edges) {
        if (edge.border()) continue;
        const Vec3 way = panel.points[U(edge.b)] - panel.points[U(edge.a)];
        const double length = Length(way);
        const auto slope = [&](std::int32_t p) {
            const Vec3 in = unit(way - normal[U(p)] * Dot(way, normal[U(p)])) * length;
            return Vec2{Dot(across[U(p)], in), Dot(up[U(p)], in)} * (1.0 / area[U(p)]);
        };
        Vec2 middle = (slope(edge.a) - slope(edge.b)) * 0.125;
        const double most = kMostCurve * length, far = Length(middle);
        if (!std::isfinite(far)) continue;
        if (far > most) middle = middle * (most / far);
        for (const std::int32_t f : edge.face) {
            const Tri& tri = panel.triangles[U(f)];
            for (std::size_t k = 0; k < 3; ++k) {
                if (std::minmax(tri[k], tri[(k + 1) % 3]) == std::pair{edge.a, edge.b}) out[U(f)][k] = middle;
            }
        }
    }
    return out;
}

}  // namespace uzp::surface
