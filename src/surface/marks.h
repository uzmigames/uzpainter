#pragma once

// Single marks laid at a point of the model (a scar, make-up, stubble; `python/PAINT.md`, "Marks"): the picture
// of the mark goes over the paint that is there, in millimetres, across the cuts of the UV.

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "surface/surface.h"

namespace uzp::surface {

/// What a mark does to the skin, texel by texel; all zero does nothing.
struct MarkPicture {
    enum : std::size_t { kAmount, kLight, kRed, kYellow, kShine, kSmooth, kCavity, kRelief, kParts };
    /// kLight to kShine are times the amount already; kSmooth is 1 - keep; kRelief is in millimetres.
    using Print = std::array<float, kParts>;

    std::uint32_t width = 0, height = 0;
    std::vector<Print> prints;  ///< rows top first
};

/// The PNG files of a mark, at least one, all of one size:
/// `colour`: the change in CIELAB, 128 + 2 per unit, and the amount in the alpha;
/// `skin`: red the change of the roughness, 128 + 255 * change; green how much of the skin's own relief is kept; blue small shadows;
/// `relief`: 16 bit, 32768 + micrometres.
MarkPicture ReadMark(const std::optional<std::string>& colour, const std::optional<std::string>& skin, const std::optional<std::string>& relief);

struct Mark {
    std::string name;         ///< what a message calls it
    MarkPicture picture;
    Vec3 at{};                ///< centimetres, as `Surface`
    Vec3 up{0.0, 1.0, 0.0};   ///< the top of the picture points there
    double size_mm = 0.0;     ///< the width of the picture
    double turn = 0.0;        ///< degrees, counter-clockwise seen from outside
    double depth = 1.0;       ///< of the relief
    double strength = 1.0;    ///< of all the rest
    double reach_mm = 12.0;   ///< from the plane through `at`: beyond it nothing is printed
    bool flip = false;        ///< left and right of the picture change places
};

/// `mark` on the other side of x = 0.
Mark Mirrored(Mark mark);

/// The paint of a square sheet, rows top first.
struct MarkedPaint {
    std::uint32_t size = 0;
    std::vector<std::array<float, 3>> colour;  ///< linear
    std::vector<float> rough;
    std::vector<float> height;  ///< 100 is one side of the sheet, as the engine turns it into a normal
};

/// The layer that turns the paint into the marked one, as PNG files.
struct MarksLayer {
    std::string colour;  ///< sRGB
    std::string rough;
    std::string height;  ///< to add: 0.5 is no change, 0 is -1 and 1 is +1
    std::string mask;    ///< white where a mark changes something
    std::vector<std::size_t> texels;  ///< of the islands, per mark
};

/// Lays `marks` in their order, each over the one before. Throws `SurfaceError` with every mark that cannot be laid.
MarksLayer LayMarks(const Surface& surface, std::int32_t material, const std::vector<Mark>& marks, MarkedPaint paint);

}  // namespace uzp::surface
