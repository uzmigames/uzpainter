#include "surface/nearest.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

namespace uzp::surface {

namespace {

using uv::Vec3;

constexpr std::uint32_t kLeaf = 4;

Vec3 Low(Vec3 a, Vec3 b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
Vec3 High(Vec3 a, Vec3 b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
double Axis(Vec3 v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }

double BoxSquared(Vec3 low, Vec3 high, Vec3 p) {
    const auto out = [](double l, double h, double v) { return std::max({l - v, v - h, 0.0}); };
    const Vec3 d{out(low.x, high.x, p.x), out(low.y, high.y, p.y), out(low.z, high.z, p.z)};
    return Dot(d, d);
}

/// The weights of the point of a triangle nearest to `p` (Ericson, Real-Time Collision Detection, 5.1.5).
std::array<double, 3> Closest(const std::array<Vec3, 3>& t, Vec3 p) {
    const Vec3 ab = t[1] - t[0], ac = t[2] - t[0], ap = p - t[0];
    const double d1 = Dot(ab, ap), d2 = Dot(ac, ap);
    if (d1 <= 0.0 && d2 <= 0.0) return {1.0, 0.0, 0.0};
    const Vec3 bp = p - t[1];
    const double d3 = Dot(ab, bp), d4 = Dot(ac, bp);
    if (d3 >= 0.0 && d4 <= d3) return {0.0, 1.0, 0.0};
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0) return {1.0 - d1 / (d1 - d3), d1 / (d1 - d3), 0.0};
    const Vec3 cp = p - t[2];
    const double d5 = Dot(ab, cp), d6 = Dot(ac, cp);
    if (d6 >= 0.0 && d5 <= d6) return {0.0, 0.0, 1.0};
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) return {1.0 - d2 / (d2 - d6), 0.0, d2 / (d2 - d6)};
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0.0 && d4 - d3 >= 0.0 && d5 - d6 >= 0.0) {
        const double w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return {0.0, 1.0 - w, w};
    }
    const double sum = va + vb + vc;
    return {va / sum, vb / sum, vc / sum};
}

}  // namespace

NearestPoint::NearestPoint(std::vector<std::array<Vec3, 3>> triangles) : m_triangles(std::move(triangles)) {
    m_order.resize(m_triangles.size());
    std::iota(m_order.begin(), m_order.end(), 0);
    if (!m_order.empty()) Build(0, static_cast<std::uint32_t>(m_order.size()));
}

void NearestPoint::Build(std::uint32_t first, std::uint32_t count) {
    const auto at = [this](std::int32_t i) -> const std::array<Vec3, 3>& { return m_triangles[static_cast<std::size_t>(i)]; };
    const auto centre = [&](std::int32_t i) { return at(i)[0] + at(i)[1] + at(i)[2]; };
    Vec3 low = at(m_order[first])[0], high = low, inner = centre(m_order[first]), outer = inner;
    for (std::uint32_t i = first; i < first + count; ++i) {
        for (const Vec3 corner : at(m_order[i])) {
            low = Low(low, corner);
            high = High(high, corner);
        }
        inner = Low(inner, centre(m_order[i]));
        outer = High(outer, centre(m_order[i]));
    }
    const std::size_t node = m_nodes.size();
    m_nodes.push_back({low, high, first, count});
    if (count <= kLeaf) return;
    const Vec3 span = outer - inner;
    const int axis = span.x >= span.y && span.x >= span.z ? 0 : span.y >= span.z ? 1 : 2;
    const std::uint32_t half = count / 2;
    const auto begin = m_order.begin() + first;
    std::nth_element(begin, begin + half, begin + count, [&](std::int32_t a, std::int32_t b) {
        const double x = Axis(centre(a), axis), y = Axis(centre(b), axis);
        return x != y ? x < y : a < b;
    });
    Build(first, half);
    m_nodes[node].first = static_cast<std::uint32_t>(m_nodes.size());
    m_nodes[node].count = 0;
    Build(first + half, count - half);
}

NearestPoint::Hit NearestPoint::Find(Vec3 point, double within, const std::function<bool(std::int32_t)>& accept) const {
    Hit hit;
    if (m_nodes.empty()) return hit;
    double best = within * within;
    std::array<std::pair<std::uint32_t, double>, 64> stack;
    std::size_t depth = 0;
    stack[depth++] = {0, BoxSquared(m_nodes[0].low, m_nodes[0].high, point)};
    while (depth > 0) {
        const auto [index, distance] = stack[--depth];
        if (distance > best) continue;
        const Node& node = m_nodes[index];
        if (node.count == 0) {
            const std::uint32_t a = index + 1, b = node.first;
            const std::pair near{a, BoxSquared(m_nodes[a].low, m_nodes[a].high, point)};
            const std::pair far{b, BoxSquared(m_nodes[b].low, m_nodes[b].high, point)};
            const bool swap = far.second < near.second;
            stack[depth++] = swap ? near : far;
            stack[depth++] = swap ? far : near;
            continue;
        }
        for (std::uint32_t i = node.first; i < node.first + node.count; ++i) {
            const std::int32_t t = m_order[i];
            if (accept && !accept(t)) continue;
            const auto& corners = m_triangles[static_cast<std::size_t>(t)];
            const std::array<double, 3> w = Closest(corners, point);
            const Vec3 d = corners[0] * w[0] + corners[1] * w[1] + corners[2] * w[2] - point;
            const double squared = Dot(d, d);
            if (squared > best || (squared == best && hit.triangle >= 0 && hit.triangle < t)) continue;
            best = squared;
            hit = {t, std::sqrt(squared), w};
        }
    }
    return hit;
}

void NearestPoint::Near(Vec3 point, double within, const std::function<void(std::int32_t)>& visit) const {
    (void)Find(point, within, [&](std::int32_t triangle) {
        visit(triangle);
        return false;
    });
}

}  // namespace uzp::surface
