#pragma once

// Alphas laid many times (`python/PAINT.md`, "Stamps"): a cloth, a leather or a field of scales over a whole region, a
// grid of single ones, or single ones scattered over it.
//
// A pattern needs a plane: the one that `panels.h` lays the region in. It goes on over the cuts of the UV where their
// edges fit, in its true size, and breaks at the others as at the seams of a garment.

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "surface/stamps.h"

namespace uzp::surface {

/// How much one differs from the next, each way and evenly spread.
struct Vary {
    double size = 0.0;   ///< 0.2: 0.8 to 1.2 times
    double turn = 0.0;   ///< degrees
    double place = 0.0;  ///< millimetres; of a grid alone
    double depth = 0.0;  ///< as `size`
};

struct Pattern {
    std::string name;  ///< what a message calls it
    std::vector<std::pair<std::shared_ptr<const Alpha>, double>> alphas;  ///< with the share of each
    Vec3 up{0.0, 1.0, 0.0};  ///< the top of the pictures points there, as the mean over a part
    double turn = 0.0;       ///< degrees, counter-clockwise seen from outside
    double size = 1.0, depth = 1.0;
    std::optional<std::array<double, 2>> step_mm;  ///< from one to the next, across and up; none: the picture repeats
    double shift = 0.0;   ///< every second row, in steps across
    double amount = 1.0;  ///< the share of the places that have one
    bool whole = false;   ///< leaves out the ones that the border of the region would cut
    double even_cm = 8.0; ///< folds of the mesh smaller than this do not bend the threads
    Vary vary;
    std::int64_t seed = 1;
    Overlap overlap = Overlap::higher;
};

/// The texels of a region, rows top first, 1 or 0; empty: the whole sheet.
using Ground = std::vector<char>;

struct PatternSheet {
    StampSheet sheet;            ///< `texels` has one number, of the region
    std::size_t parts = 0;       ///< over which the pattern goes on without a break
    double stretch = 1.0;        ///< the longer way over the shorter one: 90 % of the area has less
    double seams_cm = 0.0;       ///< of the cuts of the UV where it breaks
    std::size_t placed = 0;      ///< how many single ones; 0 for a picture that repeats
};

/// Throws `SurfaceError`.
PatternSheet LayPattern(const Surface& surface, std::int32_t material, const Ground& ground, const Pattern& pattern, std::uint32_t size);

/// Places at least `apart_mm` from each other all over the ground, in no order, each with its stamp: `step_mm`, `shift`,
/// `vary.place` and `whole` are not used. The same seed gives the same ones with any number of threads.
std::vector<Stamp> Scatter(const Surface& surface, std::int32_t material, const Ground& ground, const Pattern& pattern, double apart_mm, std::uint32_t size);

}  // namespace uzp::surface
