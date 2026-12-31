#pragma once

// The picture that strands and vessels are laid on, one over the other: colour, height and how much is covered.

#include <span>
#include <vector>

#include "eyes/noise.h"
#include "eyes/shape.h"

namespace uzp::eyes {

struct Sheet {
    std::size_t side = 0;
    double scale = 0;            ///< texels in half a width of the iris
    Plane x, y;                  ///< where each texel lies
    std::vector<float> colour;   ///< three a texel, as a picture holds them
    Plane high, cover;
};

/// A point of a thread: half width, strength (0 to 1), height of its lower side, colour.
struct Knot {
    double x = 0, y = 0, wide = 0, strong = 0, high = 0;
    Rgb colour;
};
struct Thread {
    std::vector<Knot> knots;
    double dent = 0.4;   ///< how much darker it is at its sides
    bool soft = false;   ///< it fades out to its sides; else it has an edge
    double shine = 0.0;  ///< how much paler its crest is
};

/// Lays the threads in their order, round in section and at their ends. Each is one body: where it bends, its pieces do not
/// darken each other and leave no gap. With `warp` their points are lengths along the ball. The
/// result does not depend on the number of processor threads.
void Lay(Sheet& sheet, std::span<const Thread> threads, const Warp* warp = nullptr);

}  // namespace uzp::eyes
