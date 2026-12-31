#pragma once

// Chance and noise of the eye maps. The numbers come from a small generator of our own: the
// distributions of the standard library differ between compilers, and one seed must give one eye.

#include <cstdint>
#include <functional>
#include <vector>

#include "eyes/math.h"

namespace uzp::eyes {

/// Numbers from a seed and a `stream`. Every use has a stream of its own, so a change of one setting does
/// not deal the others anew. Two draws never stand in one expression: C++ does not say which comes first.
class Random {
public:
    Random(std::uint64_t seed, std::uint64_t stream);

    double Unit();                                                              ///< 0 up to, not including, 1
    double Between(double low, double high) { return low + (high - low) * Unit(); }
    double Normal(double middle = 0.0, double spread = 1.0);
    std::size_t Below(std::size_t count) { return static_cast<std::size_t>(Unit() * static_cast<double>(count)); }
    double Sign() { return Unit() < 0.5 ? -1.0 : 1.0; }

private:
    std::uint64_t state_;
};

/// A square picture of one number a texel.
using Plane = std::vector<float>;

/// Runs `body(row)` for every row, on the project's threads.
void ForRows(std::size_t rows, const std::function<void(std::size_t)>& body);

/// Noise of about -1 to 1 on a grid of points, smooth between them.
class Lattice {
public:
    /// `wraps`: the columns close to a ring.
    Lattice(Random& random, std::size_t columns, std::size_t rows, bool wraps);
    float At(double x, double y) const;  ///< in points of the grid; held at the borders

private:
    std::size_t columns_, rows_;
    bool wraps_;
    std::vector<float> points_;  ///< with three more columns and rows, so that a sample never asks for the border
};

/// Noise round the pupil: `around` points in a turn, `along` from the pupil's edge to the rim.
class Field {
public:
    Field(Random& random, int around, double along);
    float operator()(double turns, double depth) const;  ///< `turns` in whole turns, of any size

private:
    double around_, along_;
    std::size_t rows_;
    Lattice lattice_;
    double start_;  ///< in turns. Noises that all began at angle 0 had their peaks there together: a point stood out of the rim
};

/// Even noise with spots of `size` of the picture's width, sampled at 0..1 of width and height.
class Spots {
public:
    Spots(Random& random, double size);
    float At(double u, double v) const;

private:
    std::size_t side_;
    Plane points_;
};

/// Gaussian blur in place of a picture of `side` texels and `channels` numbers a texel, held at the borders.
void Blur(std::vector<float>& picture, std::size_t side, std::size_t channels, double sigma);

/// `count` random numbers along a line, smooth over `sigma` of them, of spread 1.
std::vector<double> Winding(Random& random, std::size_t count, double sigma);

}  // namespace uzp::eyes
