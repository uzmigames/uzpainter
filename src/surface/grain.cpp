#include "surface/grain.h"

#include <algorithm>
#include <cmath>

namespace uzp::surface {

namespace {

/// A number from 0 to 1 per lattice point (the finalizer of SplitMix64).
double Lattice(std::int64_t x, std::int64_t y, std::int64_t z, std::uint64_t seed) {
    std::uint64_t h = seed + static_cast<std::uint64_t>(x) * 0x9e3779b97f4a7c15u + static_cast<std::uint64_t>(y) * 0xc2b2ae3d27d4eb4fu +
                      static_cast<std::uint64_t>(z) * 0x165667b19e3779f9u;
    h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9u;
    h = (h ^ (h >> 27)) * 0x94d049bb133111ebu;
    return static_cast<double>((h ^ (h >> 31)) >> 11) * 0x1p-53;
}

double ValueNoise(double x, double y, double z, std::uint64_t seed) {
    const double fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
    const auto ease = [](double t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); };
    const double u = ease(x - fx), v = ease(y - fy), w = ease(z - fz);
    const auto ix = static_cast<std::int64_t>(fx), iy = static_cast<std::int64_t>(fy), iz = static_cast<std::int64_t>(fz);
    double out = 0.0;
    for (int i = 0; i < 8; ++i) {
        const int dx = i & 1, dy = (i >> 1) & 1, dz = i >> 2;
        out += (dx ? u : 1.0 - u) * (dy ? v : 1.0 - v) * (dz ? w : 1.0 - w) * Lattice(ix + dx, iy + dy, iz + dz, seed);
    }
    return out;
}

double Octaves(Vec3 p, const Grain& grain) {
    double sum = 0.0, strength = 1.0, all = 0.0, scale = 1.0;
    for (int octave = 0; octave < grain.octaves; ++octave) {
        const std::uint64_t seed = (static_cast<std::uint64_t>(grain.seed) * 64 + static_cast<std::uint64_t>(octave) + 1) * 0xd6e8feb86659fd93u;
        sum += strength * ValueNoise(p.x / grain.cell[0] * scale, p.y / grain.cell[1] * scale, p.z / grain.cell[2] * scale, seed);
        all += strength;
        strength *= 0.5;
        scale *= 2.0;
    }
    return sum / all;
}

double Lines(double value, const Grain& grain) { return grain.ridge ? 1.0 - std::abs(2.0 * value - 1.0) : value; }

}  // namespace

double NoiseAt(Vec3 p, const Grain& grain) { return Lines(Octaves(p, grain), grain); }

double NoiseAlong(Vec3 p, Vec3 way, double along, const Grain& grain) {
    const double across = grain.cell[0];
    const int steps = std::clamp(static_cast<int>(std::ceil(along / across * 2.0)), 0, 32);
    if (steps < 2) return NoiseAt(p, grain);
    double sum = 0.0;
    for (int i = 0; i <= steps; ++i) sum += Octaves(p + way * (along * (static_cast<double>(i) / steps - 0.5)), grain);
    // The mean over n patches of its own varies less by the root of n.
    const double patches = 1.0 + along / across;
    return Lines(std::clamp(0.5 + (sum / (steps + 1) - 0.5) * std::sqrt(patches), 0.0, 1.0), grain);
}

Spread::Spread(const Grain& grain) {
    constexpr std::size_t kPlaces = 1 << 16;
    Grain unit = grain;
    unit.cell.fill(1.0);
    m_values.reserve(kPlaces);
    // Places that fill space evenly (the additive recurrence of the plastic numbers), far apart in the noise.
    for (std::size_t i = 0; i < kPlaces; ++i) {
        const auto n = static_cast<double>(i);
        const auto part = [](double v) { return v - std::floor(v); };
        m_values.push_back(NoiseAt({part(n * 0.8191725133961645) * 97.0, part(n * 0.6710436067037893) * 97.0, part(n * 0.5497004779019703) * 97.0}, unit));
    }
    std::ranges::sort(m_values);
}

double Spread::operator()(double value) const {
    const auto above = std::ranges::upper_bound(m_values, value);
    if (above == m_values.begin()) return 0.0;
    if (above == m_values.end()) return 1.0;
    const double low = *(above - 1), high = *above;
    return (static_cast<double>(above - m_values.begin() - 1) + (value - low) / (high - low)) / static_cast<double>(m_values.size() - 1);
}

}  // namespace uzp::surface
