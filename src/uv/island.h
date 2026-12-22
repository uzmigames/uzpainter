#pragma once

// One connected part made into one island (`UV.md` §2 to §4): the base cut, more cuts while they
// help, the flat shape in the part's own size times its density, and its up direction turned up.

#include <array>
#include <vector>

#include "uv/flatten.h"
#include "uv/seams.h"

namespace uzp::uv {

struct PartRules {
    SeamRules seams;
    double density = 1.0;    ///< texels per length against a part of density 1
    int cuts = 6;            ///< extra cuts allowed
    double stretch = 1.4;    ///< extra cuts are tried while the p90 of the stretch is above this
    Vec3 up{0.0, 0.0, 1.0};  ///< points up in the sheet
};

using UvTri = std::array<Vec2, 3>;

struct Island {
    std::vector<UvTri> uv;         ///< per triangle of the piece, in its unit of length
    std::vector<Stretch> stretch;  ///< per triangle
    double p90 = 0.0;
    double seam_length = 0.0;      ///< of the cuts inside the part, in its unit of length
    int extra_cuts = 0;
    int iterations = 0;
};

/// Throws `UvError` when the part cannot be opened or flattened.
Island MakeIsland(const Piece& piece, const PartRules& rules, unsigned workers);

/// The parts of the piece connected through edges: the component of every triangle, and their count.
std::pair<std::vector<std::int32_t>, std::size_t> Components(const Piece& piece);

/// How much each triangle shows, 0 to 1: the share of the sky it sees past the whole mesh, times
/// how far it faces `from` (one direction per triangle). Embree casts the rays; throws `UvError`
/// when it does not load.
std::vector<double> Visibility(const Piece& mesh, const std::vector<Vec3>& from, unsigned workers);

}  // namespace uzp::uv
