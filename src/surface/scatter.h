#pragma once

// Places scattered over a surface, and a grid to find them by: what the nets of cells and the trees of
// veins (`SURFACE.md` §2) are made from. The same seed gives the same places with any number of threads.

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "surface/surface.h"

namespace uzp::surface {

/// A number from 0 to 1 for item `a` (and `b`) of a seed (the finalizer of SplitMix64).
double Random(std::int64_t seed, std::uint64_t a, std::uint64_t b = 0);

/// Items by the cube of space they are in.
class Buckets {
public:
    explicit Buckets(double side) : m_side(side) {}

    void Add(Vec3 low, Vec3 high, std::uint32_t item);
    /// Every item of the cube `p` is in and of the `rings` of cubes around it.
    template <typename F>
    void Around(Vec3 p, int rings, F&& f) const {
        const Cube c = CubeOf(p);
        for (std::int64_t z = c.z - rings; z <= c.z + rings; ++z) {
            for (std::int64_t y = c.y - rings; y <= c.y + rings; ++y) {
                for (std::int64_t x = c.x - rings; x <= c.x + rings; ++x) {
                    const auto found = m_items.find(Key({x, y, z}));
                    if (found == m_items.end()) continue;
                    for (const std::uint32_t item : found->second) f(item);
                }
            }
        }
    }

private:
    struct Cube {
        std::int64_t x = 0, y = 0, z = 0;
    };
    [[nodiscard]] Cube CubeOf(Vec3 p) const;
    static std::uint64_t Key(Cube c);

    double m_side;
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> m_items;
};

/// Of `candidates`, taken in an order the seed gives, the ones at least `apart` from every one taken before.
std::vector<std::int32_t> Apart(const std::vector<Vec3>& points, const std::vector<std::int32_t>& candidates, double apart, std::int64_t seed);

}  // namespace uzp::surface
