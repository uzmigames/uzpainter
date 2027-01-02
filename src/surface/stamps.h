#pragma once

// Alphas laid on the model (`python/PAINT.md`, "Stamps"): a grey picture of heights with a true size, such as a rivet
// or a stretch of seam, brought to the texels of the sheet as a height in millimetres, which the layers of a paint plan
// use as a mask and as relief.
//
// The picture follows the surface: from the triangle under its middle the others are unfolded one by one into its
// plane, so it is not stretched on what bends one way, as a sleeve or a belt, and little on the rest.

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "surface/surface.h"

namespace uzp::surface {

/// What a picture gives a place: the height in millimetres, times the cover, and the cover.
struct Print {
    double mm = 0.0, cover = 0.0;
};

struct Alpha {
    /// The picture, then each time half of it: a texel takes the one whose dots are as fine as it is.
    struct Level {
        std::uint32_t width = 0, height = 0;
        std::vector<float> mm;     ///< the height, times the cover; rows top first
        std::vector<float> cover;  ///< 0 to 1: the alpha channel of the PNG, 1 without one
    };
    std::vector<Level> levels;
    double width_mm = 0.0, length_mm = 0.0;

    /// At `x` to the right and `y` up from the middle, in millimetres, in the level whose dots are at most `dot` apart;
    /// nothing beyond the picture, or with `across` and `along` it begins again there.
    [[nodiscard]] Print At(double x, double y, double dot, bool across, bool along) const;
};

/// What shows where two lie on one place: the one that stands farther from the surface, both heights added, or the later one.
enum class Overlap { higher, sum, later };
Print Over(const Print& below, const Print& above, Overlap rule);

/// `png`: 8 or 16 bits, black is `low_mm` over the surface and white `high_mm`.
Alpha ReadAlpha(std::string_view png, double width_mm, double length_mm, double low_mm, double high_mm);

struct Stamp {
    std::string name;  ///< what a message calls it
    std::shared_ptr<const Alpha> alpha;
    Vec3 at{};                ///< centimetres, as `Surface`
    Vec3 up{0.0, 1.0, 0.0};   ///< the top of the picture points there
    double size = 1.0;        ///< times the true size, the height too
    double depth = 1.0;       ///< times the height alone
    double turn = 0.0;        ///< degrees, counter-clockwise seen from outside
    double bend = 80.0;       ///< degrees: no print where the surface faces this far from where it does at `at`
    bool flip = false;        ///< left and right of the picture change places
    bool may_miss = false;    ///< one of many: no complaint when it prints on no texel
};

/// `stamp` on the other side of x = 0.
Stamp Mirrored(Stamp stamp);

/// What stamps give the texels of a square sheet, rows top first.
struct StampSheet {
    std::uint32_t size = 0;
    std::vector<float> mm;      ///< the height over the surface, times the cover
    std::vector<float> cover;
    std::vector<float> relief;  ///< `mm` as the Height channel holds it: 100 is one side of the sheet
    std::vector<float> chance;  ///< of strokes alone: a number from 0 to 1 that each has for itself
    std::vector<std::size_t> texels;  ///< of the islands, per stamp
    double texel_mm = 0.0;            ///< the largest texel printed on
    std::string too_deep;             ///< the stamps whose relief a height map cannot hold, one a line

    /// A mask, 16 bits: 0 where the height is `from` and 1 where it is `to`, times the cover; with `chances` also times
    /// 0 where `chance` is the first and 1 where it is the second.
    [[nodiscard]] std::string MaskPng(double from, double to, const std::pair<double, double>* chances = nullptr) const;
    /// The relief, 16 bits: 0.5 is none, 0 is -1 and 1 is +1. Throws `SurfaceError` when it is `too_deep`.
    [[nodiscard]] std::string ReliefPng() const;

    /// Notes in `too_deep` that the relief of `name`, at most `relief`, is more than a height map holds.
    void Deep(const std::string& name, float relief);
    /// Gives the texels around an island what is at its edge.
    void Pad(const Texels& covered);
};

/// Throws `SurfaceError` with every stamp that cannot be laid.
StampSheet LayStamps(const Surface& surface, std::int32_t material, const std::vector<Stamp>& stamps, std::uint32_t size,
                     Overlap overlap = Overlap::higher);

}  // namespace uzp::surface
