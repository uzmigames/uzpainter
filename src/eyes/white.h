#pragma once

// The white of the eye: its uneven skin, and trees of vessels that are grown. They enter at the corners and under the
// lids, wind, fork and thin on their way to the iris: deep violet ones under the skin, fine ones, then red ones, and
// a few thick trunks on top.

#include "eyes/sheet.h"

namespace uzp::eyes {

struct White {
    Sheet sheet;   ///< colour, and the height and cover of the vessels; places are lengths along the ball
    Plane relief, rough;
};

/// The white of a picture of `side` texels, `scale` of them in half a width of the iris.
White PaintWhite(const Settings& settings, const Warp& warp, std::size_t side, double scale);

}  // namespace uzp::eyes
