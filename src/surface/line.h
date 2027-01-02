#pragma once

// An alpha or a profile along a line on the model (`python/PAINT.md`, "Stamps"): a seam, a cord, a chain, a weld, a
// fillet.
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

struct Line {
    struct Way {
        std::vector<Vec3> points;    ///< centimetres, as `Surface`
        std::vector<double> widths;  ///< times the size, at each point; empty: 1
        bool closed = false;
        bool flip = false;           ///< left and right of the picture change places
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

/// Throws `SurfaceError` with every way that cannot be laid.
LineSheet LayLine(const Surface& surface, std::int32_t material, const Line& line, std::uint32_t size);

}  // namespace uzp::surface
