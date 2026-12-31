#pragma once

// Where things lie on the picture of an eye, seen from the front with the pupil in the middle. Lengths are in
// half widths of the iris, x to the right and y up. The iris is true to size; the white beyond it is drawn
// together, so that one picture holds the ball to `reach`.

#include "eyes/settings.h"

namespace uzp::eyes {

struct Point {
    double x = 0, y = 0;
};

/// Length along the ball from the middle <-> distance from the middle of the picture.
class Warp {
public:
    explicit Warp(const Settings& settings);
    double ToPicture(double along) const;
    double ToBall(double distance) const;
    double Slope(double along) const;  ///< of `ToPicture`
    double far() const { return far_; }  ///< along the ball to the edge of the picture

private:
    double room_, span_, all_, far_;
};

/// The rings of equal depth round the pupil: 0 its edge, 1 the rim of the iris, below 0 in the hole.
class Rings {
public:
    explicit Rings(const Settings& settings);
    Point Place(double angle, double depth) const;
    struct Spot {
        double turns, depth;
    };
    Spot Find(double x, double y) const;  ///< the other way round

private:
    struct Line {
        double a, b, p;  ///< half width, half height, roundness
    };
    Line At(double depth) const;
    Line pupil_;
};

}  // namespace uzp::eyes
