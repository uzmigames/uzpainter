#include "eyes/shape.h"

namespace uzp::eyes {

namespace {

constexpr double kLimit = 1.12;  ///< up to here the picture is true to size
constexpr double kTight = 1.3;   ///< how much more the far white is drawn together than the near one
constexpr double kEdge = 0.985;  ///< of the picture's half width

}  // namespace

Warp::Warp(const Settings& settings) {
    // The angle of `kLimit` on the ball: its sine is a length over the ball's radius.
    const double sine = std::min(kLimit * settings.iris, 0.98);
    room_ = kEdge / settings.share - kLimit;
    span_ = (settings.reach * kPi / 180.0 - Atan2(sine, std::sqrt(1.0 - sine * sine))) / settings.iris;
    all_ = 1.0 - Exp(-kTight);
    far_ = ToBall(kEdge / settings.share);
}

double Warp::ToPicture(double along) const {
    if (along <= kLimit) return along;
    return kLimit + room_ * (1.0 - Exp(-kTight * Clip((along - kLimit) / span_))) / all_;
}
double Warp::ToBall(double distance) const {
    if (distance <= kLimit) return distance;
    return kLimit - span_ / kTight * Log(1.0 - Clip((distance - kLimit) / room_) * all_);
}
double Warp::Slope(double along) const {
    if (along <= kLimit) return 1.0;
    return room_ * kTight / span_ * Exp(-kTight * Clip((along - kLimit) / span_)) / all_;
}

Rings::Rings(const Settings& settings) {
    switch (settings.pupil) {  // roundness: 2 an ellipse, more a bar, less pointed
        case Pupil::round: pupil_ = {0.30 * settings.open, 0.30 * settings.open, 2.0}; break;
        case Pupil::level: pupil_ = {0.50 * settings.open, 0.235, 2.7}; break;
        case Pupil::slit: pupil_ = {0.125 * settings.open, 0.76, 1.6}; break;
    }
}

Rings::Line Rings::At(double depth) const {
    const double k = std::max(depth, 0.0), near = std::max(1.0 + std::min(depth, 0.0) * 1.2, 0.02);
    return {(pupil_.a + (1.0 - pupil_.a) * k) * near, (pupil_.b + (1.0 - pupil_.b) * k) * near, pupil_.p + (2.0 - pupil_.p) * std::min(k * 1.4, 1.0)};
}

Point Rings::Place(double angle, double depth) const {
    const Line line = At(depth);
    const double c = Cos(angle), s = Sin(angle);
    const double x = line.a * Pow(std::abs(c), 2.0 / line.p), y = line.b * Pow(std::abs(s), 2.0 / line.p);
    return {c < 0.0 ? -x : x, s < 0.0 ? -y : y};
}

Rings::Spot Rings::Find(double x, double y) const {
    const double ax = std::abs(x) + 1e-6, ay = std::abs(y) + 1e-6;
    double low = -0.8, high = 2.4;
    for (int i = 0; i < 18; ++i) {
        const double middle = (low + high) / 2.0;
        const Line line = At(middle);
        const bool out = Pow(ax / line.a, line.p) + Pow(ay / line.b, line.p) > 1.0;
        (out ? low : high) = middle;
    }
    const double depth = (low + high) / 2.0;
    const Line line = At(depth);
    const double c = Pow(ax / line.a, line.p / 2.0), s = Pow(ay / line.b, line.p / 2.0);
    return {Atan2(y < 0.0 ? -s : s, x < 0.0 ? -c : c) / kTurn, depth};
}

}  // namespace uzp::eyes
