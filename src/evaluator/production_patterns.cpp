#include "evaluator/production_patterns.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <map>
#include <mutex>
#include <span>
#include <string>

#include "evaluator/parallel.h"

namespace uzp::evaluator {

namespace {

/// A well-mixed 32-bit hash of a lattice point.
uint32_t Hash(uint32_t x, uint32_t y, uint32_t seed) {
    uint32_t h = x * 0x9E3779B1u ^ (y * 0x85EBCA77u + 0x27D4EB2Fu) ^ (seed * 0xC2B2AE3Du);
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return h;
}

float Unit(uint32_t h) { return static_cast<float>(h >> 8) * (1.0f / 16777216.0f); }

uint32_t Wrap(int32_t i, uint32_t period) {
    const int32_t p = static_cast<int32_t>(period);
    const int32_t m = i % p;
    return static_cast<uint32_t>(m < 0 ? m + p : m);
}

float Fade(float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }
float Lerp(float a, float b, float t) { return a + (b - a) * t; }
float Smooth(float lo, float hi, float x) {
    const float t = std::clamp((x - lo) / (hi - lo), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/// Gradient noise with `fx` x `fy` lattice cells over the unit tile, about [-1, 1].
float Noise(float x, float y, uint32_t fx, uint32_t fy, uint32_t seed) {
    const float px = x * static_cast<float>(fx);
    const float py = y * static_cast<float>(fy);
    const float bx = std::floor(px);
    const float by = std::floor(py);
    const float tx = px - bx;
    const float ty = py - by;
    const auto ix = static_cast<int32_t>(bx);
    const auto iy = static_cast<int32_t>(by);
    const auto corner = [&](int32_t dx, int32_t dy) {
        static constexpr std::array<std::array<float, 2>, 8> kGradients{
            {{1.0f, 0.0f}, {-1.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, -1.0f},
             {0.7071068f, 0.7071068f}, {-0.7071068f, 0.7071068f}, {0.7071068f, -0.7071068f}, {-0.7071068f, -0.7071068f}}};
        const auto& g = kGradients[Hash(Wrap(ix + dx, fx), Wrap(iy + dy, fy), seed) & 7u];
        return g[0] * (tx - static_cast<float>(dx)) + g[1] * (ty - static_cast<float>(dy));
    };
    const float u = Fade(tx);
    const float v = Fade(ty);
    return 1.5f * Lerp(Lerp(corner(0, 0), corner(1, 0), u), Lerp(corner(0, 1), corner(1, 1), u), v);
}

/// `octaves` of `Noise`, each at twice the frequency and `gain` times the weight of the last.
float Fbm(float x, float y, uint32_t fx, uint32_t fy, int octaves, float gain, uint32_t seed) {
    float sum = 0.0f;
    float weight = 1.0f;
    for (int o = 0; o < octaves; ++o) {
        sum += weight * Noise(x, y, fx << o, fy << o, seed + static_cast<uint32_t>(o) * 101u);
        weight *= gain;
    }
    return sum;
}

/// The distances to the nearest and second-nearest feature points of `n` x `n` jittered cells, in cells.
std::array<float, 2> Cells(float x, float y, uint32_t n, uint32_t seed) {
    const float px = x * static_cast<float>(n);
    const float py = y * static_cast<float>(n);
    const auto ix = static_cast<int32_t>(std::floor(px));
    const auto iy = static_cast<int32_t>(std::floor(py));
    float first = 1e9f;
    float second = 1e9f;
    for (int32_t dy = -2; dy <= 2; ++dy) {
        for (int32_t dx = -2; dx <= 2; ++dx) {
            const uint32_t cx = Wrap(ix + dx, n);
            const uint32_t cy = Wrap(iy + dy, n);
            const float ox = static_cast<float>(ix + dx) + 0.08f + 0.84f * Unit(Hash(cx, cy, seed)) - px;
            const float oy = static_cast<float>(iy + dy) + 0.08f + 0.84f * Unit(Hash(cx, cy, seed + 57u)) - py;
            const float d = std::sqrt(ox * ox + oy * oy);
            if (d < first) {
                second = first;
                first = d;
            } else if (d < second) {
                second = d;
            }
        }
    }
    return {first, second};
}

/// Long thin fibres over broad soft patches: a damp film on a surface.
float FibreDamp(float x, float y) {
    const float sx = x + 0.010f * Noise(x, y, 3, 2, 11) + 0.0025f * Noise(x, y, 14, 5, 12);
    const float loud = 0.55f + 0.75f * Smooth(-0.3f, 0.7f, Noise(x, y, 9, 2, 20));
    const float fibre = 0.42f * Noise(sx, y, 19, 1, 13) + 0.50f * loud * Noise(sx, y, 53, 2, 14) +
                        0.36f * loud * Noise(sx, y, 127, 4, 15) + 0.20f * Noise(sx, y, 290, 14, 16);
    const float patch = Fbm(x + 0.05f * Noise(x, y, 4, 4, 17), y, 3, 2, 4, 0.55f, 18);
    const float grain = Fbm(x, y, 110, 110, 2, 0.6f, 19);
    return 0.78f * fibre + 0.80f * patch + 0.20f * grain;
}

/// Worm-like smears with ragged borders over broad patches: thick dried dirt.
float SmearDirt(float x, float y) {
    const float wx = x + 0.030f * Fbm(x, y, 6, 6, 3, 0.45f, 21);
    const float wy = y + 0.030f * Fbm(x, y, 6, 6, 3, 0.45f, 22);
    const float worms = 1.0f - 2.6f * std::fabs(Noise(wx, wy, 11, 11, 23));
    const float smaller = 1.0f - 2.6f * std::fabs(Noise(wx, wy, 21, 21, 24));
    const float patch = Fbm(x, y, 3, 3, 3, 0.55f, 25);
    const float ragged = Fbm(x, y, 28, 28, 5, 0.62f, 26);
    const float blend = Smooth(-0.35f, 0.45f, Noise(x, y, 5, 5, 27));
    return Lerp(0.62f * smaller, 0.78f * worms, blend) + 0.62f * patch + 0.42f * ragged;
}

/// Runs down the tile, widening and fading, over broad soft patches.
float RunLeaks(float x, float y) {
    const float sx = x + 0.022f * Fbm(x, y, 3, 2, 3, 0.45f, 31) + 0.003f * Noise(x, y, 24, 9, 32);
    const float loud = 0.35f + 1.1f * Smooth(-0.4f, 0.6f, Noise(x, y, 6, 2, 30));
    const float runs = 0.72f * Noise(sx, y, 7, 1, 33) + 0.52f * loud * Noise(sx, y, 23, 1, 34) +
                       0.34f * loud * Noise(sx, y, 61, 3, 35) + 0.20f * Noise(sx, y, 150, 7, 36);
    const float patch = Fbm(x + 0.08f * Noise(x, y, 5, 5, 37), y + 0.05f * Noise(x, y, 6, 6, 40), 3, 3, 5, 0.60f, 38);
    const float grain = Fbm(x, y, 90, 90, 3, 0.6f, 39);
    return 0.72f * runs + 0.95f * patch + 0.14f * grain;
}

/// The soft net of the borders of irregular cells, brighter where they meet.
float CellVeins(float x, float y) {
    const float wx = x + 0.020f * Fbm(x, y, 7, 7, 3, 0.45f, 41);
    const float wy = y + 0.020f * Fbm(x, y, 7, 7, 3, 0.45f, 42);
    const std::array<float, 2> large = Cells(wx, wy, 5, 43);
    const std::array<float, 2> small = Cells(wx, wy, 11, 44);
    const float net = std::exp(-3.6f * (large[1] - large[0])) + 0.65f * large[0] * large[0];
    const float fine = std::exp(-5.0f * (small[1] - small[0]));
    return net + 0.26f * fine + 0.24f * Fbm(x, y, 5, 5, 4, 0.55f, 45);
}

/// Thin branching veins: the zero lines of warped noise at two scales, fading along their length.
float BranchVeins(float x, float y) {
    const float wx = x + 0.034f * Fbm(x, y, 5, 5, 4, 0.5f, 71);
    const float wy = y + 0.034f * Fbm(x, y, 5, 5, 4, 0.5f, 72);
    const float trunk = std::exp(-16.0f * std::fabs(Noise(wx, wy, 5, 5, 73)));
    const float branch = std::exp(-13.0f * std::fabs(Noise(wx, wy, 12, 12, 74)));
    const float alive = Smooth(-0.35f, 0.35f, Noise(x, y, 6, 6, 75));
    return trunk + 0.62f * branch * alive + 0.10f * Fbm(x, y, 9, 9, 3, 0.5f, 76);
}

/// Round specks, one per cell of `n` x `n` at a free place in it and of its own size, most of them
/// small: the strongest at the point, in [0, 1].
float Specks(float x, float y, uint32_t n, uint32_t seed) {
    const float px = x * static_cast<float>(n);
    const float py = y * static_cast<float>(n);
    const auto ix = static_cast<int32_t>(std::floor(px));
    const auto iy = static_cast<int32_t>(std::floor(py));
    float strongest = 0.0f;
    for (int32_t dy = -1; dy <= 1; ++dy) {
        for (int32_t dx = -1; dx <= 1; ++dx) {
            const uint32_t cx = Wrap(ix + dx, n);
            const uint32_t cy = Wrap(iy + dy, n);
            const float ox = static_cast<float>(ix + dx) + Unit(Hash(cx, cy, seed)) - px;
            const float oy = static_cast<float>(iy + dy) + Unit(Hash(cx, cy, seed + 57u)) - py;
            const float rank = Unit(Hash(cx, cy, seed + 113u));
            const float radius = 0.07f + 0.33f * rank * rank * rank;
            const float d2 = (ox * ox + oy * oy) / (radius * radius);
            strongest = std::max(strongest, (0.35f + 0.65f * rank) * std::exp(-d2));
        }
    }
    return strongest;
}

/// Sparse fine specks, denser in broad patches: dust.
float FineDust(float x, float y) {
    const float patch = Fbm(x, y, 4, 4, 4, 0.55f, 83);
    return 1.4f * Specks(x, y, 150, 81) + 1.0f * Specks(x, y, 97, 85) + 0.9f * Specks(x, y, 41, 87) + 0.75f * patch;
}

/// Fine ragged islands gathered in broad patches: paint chipped off an edge, plates beside it whole.
float WearBreakup(float x, float y) {
    const float wx = x + 0.012f * Noise(x, y, 11, 11, 51);
    const float wy = y + 0.012f * Noise(x, y, 11, 11, 52);
    return 1.6f * Noise(wx, wy, 5, 5, 53) + Fbm(wx, wy, 22, 22, 4, 0.80f, 54);
}

/// Finer clustered specks: soil caught at the rim of a cavity.
float SoilBreakup(float x, float y) {
    const float wx = x + 0.010f * Fbm(x, y, 12, 12, 2, 0.4f, 61);
    const float wy = y + 0.010f * Fbm(x, y, 12, 12, 2, 0.4f, 62);
    return Fbm(wx, wy, 14, 14, 5, 0.78f, 63) + 0.30f * std::fabs(Noise(wx, wy, 48, 48, 64));
}

/// Broad soft clouds, a little bent: fractal noise whose octaves fade faster than they double.
float DriftMottle(float x, float y) {
    const float wx = x + 0.018f * Fbm(x, y, 4, 4, 2, 0.5f, 91);
    const float wy = y + 0.018f * Fbm(x, y, 4, 4, 2, 0.5f, 92);
    return Fbm(wx, wy, 6, 6, 6, 0.48f, 93);
}

/// Clouds curdled down to a few texels, parted by thin dark creases.
float CurdleMottle(float x, float y) {
    const float ax = x + 0.016f * Fbm(x, y, 4, 4, 3, 0.5f, 94);
    const float ay = y + 0.016f * Fbm(x, y, 4, 4, 3, 0.5f, 95);
    const float bx = ax + 0.006f * Fbm(ax, ay, 13, 13, 3, 0.55f, 96);
    const float by = ay + 0.006f * Fbm(ax, ay, 13, 13, 3, 0.55f, 97);
    return Fbm(bx, by, 8, 8, 7, 0.62f, 98) - 0.55f * std::fabs(Noise(bx, by, 17, 17, 106));
}

/// Contrasted clouds: dark basins between bright ridges, the zero lines of noise at four scales.
float RidgeMottle(float x, float y) {
    const float wx = x + 0.020f * Fbm(x, y, 4, 4, 4, 0.5f, 99);
    const float wy = y + 0.020f * Fbm(x, y, 4, 4, 4, 0.5f, 100);
    float ridges = 0.0f;
    float weight = 1.0f;
    for (uint32_t o = 0; o < 4; ++o) {
        ridges += weight * (1.0f - 2.4f * std::fabs(Noise(wx, wy, 6u << o, 6u << o, 102 + o * 101)));
        weight *= 0.42f;
    }
    return ridges + 1.5f * Fbm(x, y, 5, 5, 4, 0.5f, 103);
}

/// The crackle of a dry hide or crust: bright cracks between irregular cells about a tenth of the tile
/// wide and, in patches, between cells of half that size. A crack thins out and starts again; a cell
/// darkens from its border to its middle, so that inverted levels read as cells with a soft edge.
float CrackleNet(float x, float y) {
    const float wx = x + 0.014f * Fbm(x, y, 11, 11, 2, 0.5f, 131);
    const float wy = y + 0.014f * Fbm(x, y, 11, 11, 2, 0.5f, 132);
    const std::array<float, 2> large = Cells(wx, wy, 10, 133);
    const std::array<float, 2> small = Cells(wx, wy, 22, 134);
    const float runs = Smooth(-0.40f, 0.10f, Noise(x, y, 8, 8, 135) + 0.5f * Noise(x, y, 3, 3, 136));
    const float patch = Smooth(-0.20f, 0.35f, Fbm(x, y, 3, 3, 3, 0.5f, 137));
    const float crack = std::exp(-9.0f * (large[1] - large[0])) * (0.35f + 0.65f * runs);
    const float fine = 0.70f * std::exp(-7.0f * (small[1] - small[0])) * patch * (0.25f + 0.75f * runs);
    return std::max(crack, fine) + 0.22f * std::exp(-1.8f * (large[1] - large[0])) + 0.03f * Fbm(x, y, 40, 40, 3, 0.6f, 138);
}

/// One independent value a texel: the grain a mask's transition dissolves into.
float TexelGrain(float x, float y) {
    constexpr auto kSize = static_cast<float>(kProductionPatternSize);
    return Unit(Hash(static_cast<uint32_t>(x * kSize), static_cast<uint32_t>(y * kSize), 71));
}

struct Knot {
    float rank;
    float value;
};

struct Entry {
    std::string_view id;
    float (*noise)(float, float);
    /// The tone curve over the rank in [0, 1]: monotone, linear between knots.
    std::span<const Knot> tone;
};

constexpr std::array kDampTone{Knot{0.0f, 0.0f},   Knot{0.20f, 0.012f}, Knot{0.35f, 0.045f}, Knot{0.50f, 0.085f}, Knot{0.75f, 0.150f},
                               Knot{0.90f, 0.230f}, Knot{0.95f, 0.290f}, Knot{0.99f, 0.430f}, Knot{1.0f, 0.800f}};
constexpr std::array kDirtTone{Knot{0.0f, 0.0f},   Knot{0.05f, 0.060f}, Knot{0.12f, 0.240f}, Knot{0.25f, 0.460f}, Knot{0.50f, 0.660f},
                               Knot{0.75f, 0.890f}, Knot{0.90f, 0.990f}, Knot{0.95f, 1.0f},   Knot{1.0f, 1.0f}};
constexpr std::array kLeaksTone{Knot{0.0f, 0.0f},   Knot{0.05f, 0.010f}, Knot{0.25f, 0.240f}, Knot{0.50f, 0.480f}, Knot{0.75f, 0.700f},
                                Knot{0.95f, 0.940f}, Knot{1.0f, 1.0f}};
constexpr std::array kVeinsTone{Knot{0.0f, 0.0f},   Knot{0.25f, 0.015f}, Knot{0.50f, 0.080f}, Knot{0.75f, 0.220f}, Knot{0.90f, 0.350f},
                                Knot{0.95f, 0.440f}, Knot{0.99f, 0.620f}, Knot{1.0f, 0.900f}};
constexpr std::array kDustTone{Knot{0.0f, 0.0f},   Knot{0.50f, 0.030f}, Knot{0.75f, 0.120f}, Knot{0.90f, 0.380f},
                               Knot{0.97f, 0.750f}, Knot{1.0f, 1.0f}};
constexpr std::array kEvenTone{Knot{0.0f, 0.0f}, Knot{1.0f, 1.0f}};
/// The three mottles hold a normal distribution about 1/2, of deviation 0.13, 0.15 and 0.25: levels whose
/// middle lies just above 1/2 select a third to two fifths of the tile, with soft borders.
constexpr std::array kDriftTone{Knot{0.0f, 0.032f},   Knot{0.002f, 0.126f}, Knot{0.02f, 0.233f}, Knot{0.10f, 0.333f},
                                Knot{0.25f, 0.412f},  Knot{0.50f, 0.500f},  Knot{0.75f, 0.588f}, Knot{0.90f, 0.667f},
                                Knot{0.98f, 0.767f},  Knot{0.998f, 0.874f}, Knot{1.0f, 0.968f}};
constexpr std::array kCurdleTone{Knot{0.0f, 0.0f},    Knot{0.002f, 0.068f}, Knot{0.02f, 0.192f}, Knot{0.10f, 0.308f},
                                 Knot{0.25f, 0.399f}, Knot{0.50f, 0.500f},  Knot{0.75f, 0.601f}, Knot{0.90f, 0.692f},
                                 Knot{0.98f, 0.808f}, Knot{0.998f, 0.932f}, Knot{1.0f, 1.0f}};
constexpr std::array kRidgeTone{Knot{0.0f, 0.0f},    Knot{0.02f, 0.0f},   Knot{0.10f, 0.180f}, Knot{0.25f, 0.331f}, Knot{0.50f, 0.500f},
                                Knot{0.75f, 0.669f}, Knot{0.90f, 0.820f}, Knot{0.98f, 1.0f},   Knot{1.0f, 1.0f}};

/// Below 1/2 the cells, above it the cracks: a fifth of the tile.
constexpr std::array kCrackleTone{Knot{0.0f, 0.120f},  Knot{0.10f, 0.220f}, Knot{0.35f, 0.320f}, Knot{0.60f, 0.410f}, Knot{0.80f, 0.500f},
                                  Knot{0.88f, 0.610f}, Knot{0.95f, 0.780f}, Knot{0.99f, 0.930f}, Knot{1.0f, 1.0f}};

constexpr std::array<Entry, 13> kEntries{{{"fibre-damp", FibreDamp, kDampTone},
                                         {"smear-dirt", SmearDirt, kDirtTone},
                                         {"run-leaks", RunLeaks, kLeaksTone},
                                         {"cell-veins", CellVeins, kVeinsTone},
                                         {"branch-veins", BranchVeins, kVeinsTone},
                                         {"fine-dust", FineDust, kDustTone},
                                         {"wear-breakup", WearBreakup, kEvenTone},
                                         {"soil-breakup", SoilBreakup, kEvenTone},
                                         {"texel-grain", TexelGrain, kEvenTone},
                                         {"drift-mottle", DriftMottle, kDriftTone},
                                         {"curdle-mottle", CurdleMottle, kCurdleTone},
                                         {"ridge-mottle", RidgeMottle, kRidgeTone},
                                         {"crackle-net", CrackleNet, kCrackleTone}}};

const Entry* Find(std::string_view id) {
    const auto it = std::find_if(kEntries.begin(), kEntries.end(), [&](const Entry& e) { return e.id == id; });
    return it == kEntries.end() ? nullptr : &*it;
}

float Tone(std::span<const Knot> tone, float rank) {
    for (size_t k = 1; k < tone.size(); ++k) {
        if (rank <= tone[k].rank) {
            const Knot& a = tone[k - 1];
            const Knot& b = tone[k];
            return Lerp(a.value, b.value, (rank - a.rank) / (b.rank - a.rank));
        }
    }
    return tone.back().value;
}

std::shared_ptr<const ProductionPattern> Make(const Entry& entry) {
    constexpr uint32_t kSize = kProductionPatternSize;
    auto pattern = std::make_shared<ProductionPattern>();
    pattern->size = kSize;
    pattern->values.resize(size_t{kSize} * kSize);
    ForEachRange(size_t{kSize} * kSize, [&](size_t first, size_t last) {
        for (size_t t = first; t < last; ++t) {
            pattern->values[t] = entry.noise((static_cast<float>(t % kSize) + 0.5f) / kSize,
                                             (static_cast<float>(t / kSize) + 0.5f) / kSize);
        }
    });
    // The rank of each value, through a histogram fine enough that a bin holds a few texels.
    const auto [lo, hi] = std::minmax_element(pattern->values.begin(), pattern->values.end());
    const float low = *lo;
    constexpr uint32_t kBins = 1u << 16;
    const float scale = static_cast<float>(kBins - 1) / std::max(*hi - low, 1e-12f);
    std::vector<uint32_t> counts(kBins, 0);
    for (const float v : pattern->values) ++counts[static_cast<uint32_t>((v - low) * scale)];
    std::vector<float> table(kBins);
    uint64_t below = 0;
    for (uint32_t b = 0; b < kBins; ++b) {
        const double middle = static_cast<double>(below) + 0.5 * counts[b];
        table[b] = Tone(entry.tone, static_cast<float>(middle / static_cast<double>(pattern->values.size())));
        below += counts[b];
    }
    for (float& v : pattern->values) v = table[static_cast<uint32_t>((v - low) * scale)];
    return pattern;
}

}  // namespace

bool IsProductionPattern(std::string_view id) { return Find(id) != nullptr; }

std::shared_ptr<const ProductionPattern> ProductionPatternOf(std::string_view id) {
    const Entry* entry = Find(id);
    if (entry == nullptr) return nullptr;
    static std::mutex mutex;
    static std::map<std::string, std::shared_ptr<const ProductionPattern>, std::less<>> made;
    std::lock_guard lock(mutex);
    std::shared_ptr<const ProductionPattern>& pattern = made[std::string(id)];
    if (!pattern) pattern = Make(*entry);
    return pattern;
}

}  // namespace uzp::evaluator
