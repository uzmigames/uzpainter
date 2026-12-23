#pragma once

// The noise of the part masks (`SURFACE.md` §2). It belongs to the place in space, not to the UV, so it has
// no seams, and the same numbers give the same noise on every machine.

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "surface/surface.h"

namespace uzp::surface {

/// Value noise in space: `cell` is the size of its largest patches, in centimetres.
struct Grain {
    std::array<double, 3> cell{};  ///< along the axes of the file's scene; {across, across, along} a part or a fold
    bool with_part = false;        ///< it runs along the part
    std::optional<double> folds;   ///< it runs along the folds of the high of this size, in centimetres
    int octaves = 3;
    std::int64_t seed = 0;
    bool ridge = false;  ///< the thin lines where the noise crosses its middle
};

/// The noise at `p`, from 0 to 1 around 0.5: octaves of value noise, each half as large and as
/// strong as the one before.
double NoiseAt(Vec3 p, const Grain& grain);

/// The noise at `p` drawn out along the unit vector `way`, `along` centimetres: the mean of the noise on that line,
/// with the contrast it had.
double NoiseAlong(Vec3 p, Vec3 way, double along, const Grain& grain);

/// How high a value of a grain's noise ranks among all it takes, from 0 to 1: as many places below 0.2 as above 0.8.
/// Noise as it is lies close to its middle.
class Spread {
public:
    explicit Spread(const Grain& grain);
    [[nodiscard]] double operator()(double value) const;

private:
    std::vector<double> m_values;  ///< in order
};

}  // namespace uzp::surface
