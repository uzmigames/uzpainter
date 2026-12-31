#pragma once

// The settings of one eye, `uz/eye/1` (`EYES.md` has the table of their names).

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

#include "eyes/math.h"
#include "uzp_core/manifest/json.h"

namespace uzp::eyes {

class EyeError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

enum class Pupil { round, level, slit };

/// Lengths are in half widths of the iris unless said otherwise. Colours are 0 to 1 as a picture holds them.
struct Settings {
    std::string name;
    std::int64_t seed = 1;
    double share = 0.66;  ///< of the picture's width that the iris takes
    double iris = 0.5;    ///< its half width in radii of the ball
    double reach = 95;    ///< degrees from the middle to the edge of the picture

    Pupil pupil = Pupil::round;
    double open = 1.0;
    double ragged = 0.012;      ///< how uneven its edge is
    double ruff = 0.030;        ///< width of the dark beads at its edge
    std::int64_t granules = 0;  ///< lumps that hang into it, above and below (llama, goat, horse)

    Rgb deep, mid, light;  ///< the back of the iris, its strands, the palest of them
    Rgb inner;             ///< the second colour, round the pupil
    double inner_width = 0.22;
    Rgb rim, hole;
    double strands = 1.0;   ///< how many
    double thick = 1.0;     ///< how wide
    double wander = 1.0;    ///< how much they bend
    double contrast = 1.0;  ///< how much their colours differ
    double tissue = 0.6;    ///< soft flesh between and over them
    std::int64_t crypts = 14, slits = 40;  ///< large and small hollows
    double collar = 0.30;                  ///< where the ring round the pupil lies: 0 the pupil, 1 the rim
    double wreath = 1.0;                   ///< how strong that ring is
    double furrows = 0.5;
    std::int64_t flecks = 7;  ///< spots of pigment
    double net = 0.0;         ///< a dark net over the strands (reptile)
    double mottle = 0.35;
    double rim_width = 0.16;

    Rgb white, corner;
    Rgb fresh, old, faded;  ///< three colours of vessels
    double blood = 0.35;
    std::int64_t trunks = 3;  ///< thick vessels
    std::int64_t veins = 26;  ///< trees of middle ones
    double vein_width = 1.0;
    std::int64_t capillaries = 500;
    double age = 0.35;

    double glow = 0.0;  ///< of the iris, and a third of it of the vessels
};

/// Reads and checks a file of settings. Throws `EyeError` for a name nobody knows, a wrong kind of value or
/// one out of its range, and `core::json`'s error for a text that is not JSON.
Settings ReadSettings(std::string_view text);

/// All the settings with the defaults filled in, as the report holds them.
core::json::Object Described(const Settings& settings);

}  // namespace uzp::eyes
