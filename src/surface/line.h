#pragma once

// An alpha or a profile along a line on the model (`python/PAINT.md`, "Stamps"): a seam, a cord, a chain, a weld, a
// fillet. And the stroke of a brush, whose tip is an alpha that is printed again and again along the line.
//
// The line goes through points that are brought to the surface and follows the surface between them. Each texel near it
// asks in space for the nearest place of the line, so the cuts of the UV do not break it.

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "surface/stamps.h"

namespace uzp::surface {

/// How the tip of a stroke gives its paint. The paint of a place goes from 0 to 1 and builds up from print to print.
struct Brush {
    double low_mm = 0.0, high_mm = 1.0;  ///< of the alpha: no paint, and all of `flow`
    double every = 0.15;      ///< from one print to the next, in lengths of the tip
    double flow = 0.5;        ///< the paint of one print
    double most = 1.0;        ///< the paint of a whole stroke
    double height_mm = 0.2;   ///< how thick the whole paint is
    double turn = 0.0;        ///< degrees: of the tip, whose top points along the stroke
    double press_size = 1.0, press_flow = 0.0;  ///< how much the pressure changes the size and the paint, 0 to 1
    double vary_size = 0.0, vary_turn = 0.0, vary_place_mm = 0.0, vary_flow = 0.0;  ///< of one print to the next, as `Vary`
    std::int64_t seed = 1;
};

struct Line {
    struct Way {
        std::vector<Vec3> points;    ///< centimetres, as `Surface`
        std::vector<double> widths;  ///< times the size, at each point, of a stroke the pressure; empty: 1
        bool closed = false;
        bool flip = false;           ///< left and right of the picture change places
        bool erase = false;          ///< of a stroke: takes paint away
    };
    std::string name;  ///< what a message calls it
    std::shared_ptr<const Alpha> alpha;  ///< its top points along the line
    std::vector<Way> ways;  ///< the later ones are laid later
    double size = 1.0, depth = 1.0;  ///< as `Stamp`
    double corner = 60.0;   ///< degrees: a point where the line turns more than this is a sharp corner, the others are rounded
    double bend = 80.0;     ///< degrees: no print where the surface faces this far from where it does at the line
    double reach_mm = 10.0; ///< from a point to the mesh
    double taper_mm = 0.0;  ///< over which an open end grows to its width and height
    double fade_mm = 0.0;   ///< over which an open end comes out of the surface
    std::optional<double> step_mm;  ///< from one picture to the next; none: each begins where the last one ends
    Overlap overlap = Overlap::later;
    bool may_miss = false;       ///< one of many: no complaint about a way that cannot be laid
    std::optional<Brush> brush;  ///< the ways are strokes; `depth`, `step_mm` and `overlap` are not used
};

/// `way` on the other side of x = 0.
Line::Way Mirrored(Line::Way way);

enum class ProfileShape { round, smooth, flat, sharp };
/// A cross-section as the same picture all the way: `round` is half of an ellipse, `smooth` runs out on both sides,
/// `flat` is level up to `edge_mm` from its sides, `sharp` is a ridge. A height below 0 is a groove.
Alpha ProfileOf(ProfileShape shape, double width_mm, double height_mm, double edge_mm);

struct LineSheet {
    StampSheet sheet;        ///< `texels` has one number for each way
    double length_cm = 0.0;  ///< of all ways
    std::size_t placed = 0;  ///< pictures one after the other: as many as fit, each a little longer or shorter
};

/// Strokes that fill a region: from each of `starts` as far one way as the other, along `way` as it lies on the surface.
struct StrokeFill {
    Vec3 way{0.0, -1.0, 0.0};
    double turn = 0.0, wander = 0.0;  ///< degrees from `way`, counter-clockwise seen from outside; and by chance, each way
    double length_mm = 20.0, vary_length = 0.0;
    std::int64_t seed = 1;
};
/// A stroke is shorter where the surface ends; one that has no room is left out.
std::vector<Line::Way> WaysFrom(const Surface& surface, std::int32_t material, const std::vector<Stamp>& starts, const StrokeFill& fill);

/// Throws `SurfaceError` with every way that cannot be laid. The same with any number of threads.
LineSheet LayLine(const Surface& surface, std::int32_t material, const Line& line, std::uint32_t size);

}  // namespace uzp::surface
