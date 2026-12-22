#pragma once

// Islands on one sheet (`UV.md` §5): none is turned, all get the same scale. Each is a mask on a
// grid that covers every cell it touches; the islands go down one by one at the first free place, and
// the largest scale over several orders and rules is kept. The result depends on the input alone.

#include <vector>

#include "uv/island.h"

namespace uzp::uv {

struct PackOptions {
    int sheet = 4096;     ///< texels
    double gap = 40.0;    ///< texels between two islands, at least
    double border = 20.0; ///< texels to the edge of the sheet, at least
    int searches = 32;    ///< orders searched
    int tries = 24;       ///< sheets laid per search
};

struct Packing {
    double scale = 0.0;           ///< sheets per unit of length
    std::vector<Vec2> offset;     ///< per island, added after the scale, in sheets
};

/// Throws `UvError` when the islands do not fit at any scale.
Packing Pack(const std::vector<Island>& islands, const PackOptions& options, unsigned workers);

}  // namespace uzp::uv
