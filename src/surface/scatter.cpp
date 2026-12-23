#include "surface/scatter.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace uzp::surface {

double Random(std::int64_t seed, std::uint64_t a, std::uint64_t b) {
    std::uint64_t h = static_cast<std::uint64_t>(seed) * 0xd6e8feb86659fd93u + (a + 1) * 0x9e3779b97f4a7c15u + (b + 1) * 0xc2b2ae3d27d4eb4fu;
    h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9u;
    h = (h ^ (h >> 27)) * 0x94d049bb133111ebu;
    return static_cast<double>((h ^ (h >> 31)) >> 11) * 0x1p-53;
}

Buckets::Cube Buckets::CubeOf(Vec3 p) const {
    const auto at = [this](double v) { return static_cast<std::int64_t>(std::floor(v / m_side)); };
    return {at(p.x), at(p.y), at(p.z)};
}

std::uint64_t Buckets::Key(Cube c) {
    const auto part = [](std::int64_t v) { return static_cast<std::uint64_t>(v) & 0x1fffffu; };
    return part(c.x) | part(c.y) << 21 | part(c.z) << 42;
}

void Buckets::Add(Vec3 low, Vec3 high, std::uint32_t item) {
    const Cube from = CubeOf(low), to = CubeOf(high);
    for (std::int64_t z = from.z; z <= to.z; ++z) {
        for (std::int64_t y = from.y; y <= to.y; ++y) {
            for (std::int64_t x = from.x; x <= to.x; ++x) m_items[Key({x, y, z})].push_back(item);
        }
    }
}

std::vector<std::int32_t> Apart(const std::vector<Vec3>& points, const std::vector<std::int32_t>& candidates, double apart, std::int64_t seed) {
    std::vector<std::pair<double, std::int32_t>> order;
    order.reserve(candidates.size());
    for (const std::int32_t c : candidates) order.emplace_back(Random(seed, static_cast<std::uint64_t>(c)), c);
    std::ranges::sort(order);
    std::vector<std::int32_t> out;
    Buckets taken(apart);
    for (const auto& [chance, c] : order) {
        const Vec3 p = points[static_cast<std::size_t>(c)];
        bool free = true;
        taken.Around(p, 1, [&](std::uint32_t other) { free = free && Length(points[other] - p) >= apart; });
        if (!free) continue;
        taken.Add(p, p, static_cast<std::uint32_t>(c));
        out.push_back(c);
    }
    return out;
}

}  // namespace uzp::surface
