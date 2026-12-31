#pragma once

// The few functions the eye maps need, from plain arithmetic alone. The C library's `sin`, `exp` and `pow`
// give other last digits on Windows than on Linux, and the same settings must give the same files on both.
// Right to about nine digits.

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

namespace uzp::eyes {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kTurn = 2.0 * kPi;

inline double Exp(double x) {
    constexpr double kLn2 = 0.693147180559945309417;
    x = std::clamp(x, -700.0, 700.0);
    const double k = std::floor(x / kLn2 + 0.5), r = x - k * kLn2;
    double sum = 1.0;
    for (int i = 9; i > 0; --i) sum = 1.0 + sum * r / i;
    return sum * std::bit_cast<double>(static_cast<std::uint64_t>(static_cast<std::int64_t>(k) + 1023) << 52);
}

/// x > 0, not subnormal.
inline double Log(double x) {
    constexpr double kLn2 = 0.693147180559945309417;
    const auto bits = std::bit_cast<std::uint64_t>(x);
    double e = static_cast<double>(static_cast<std::int64_t>(bits >> 52) - 1023);
    double m = std::bit_cast<double>((bits & 0xFFFFFFFFFFFFFull) | (std::uint64_t{1023} << 52));
    if (m > 1.41421356237309505) {
        m *= 0.5;
        e += 1.0;
    }
    const double s = (m - 1.0) / (m + 1.0), q = s * s;
    double sum = 0.0;
    for (int i = 13; i > 0; i -= 2) sum = sum * q + 1.0 / i;
    return e * kLn2 + 2.0 * s * sum;
}

/// 0 for x <= 0.
inline double Pow(double x, double p) { return x < 1e-300 ? 0.0 : Exp(p * Log(x)); }

inline double Sin(double x) {
    const double k = std::floor(x / kPi + 0.5), r = x - k * kPi, q = r * r;
    double sum = 1.0;
    for (int i = 16; i > 0; i -= 2) sum = 1.0 - sum * q / (i * (i + 1));
    return std::floor(k * 0.5) * 2.0 == k ? sum * r : -sum * r;
}
inline double Cos(double x) { return Sin(x + kPi / 2); }

inline double Atan2(double y, double x) {
    const double ax = std::abs(x), ay = std::abs(y), high = std::max(ax, ay);
    if (high <= 0.0) return 0.0;
    double z = std::min(ax, ay) / high, add = 0.0;
    if (z > 0.41421356237309505) {
        z = (z - 1.0) / (z + 1.0);
        add = kPi / 4;
    }
    const double q = z * z;
    double sum = 0.0;
    for (int i = 21; i > 0; i -= 2) sum = 1.0 / i - sum * q;
    double angle = add + z * sum;
    if (ay > ax) angle = kPi / 2 - angle;
    if (x < 0.0) angle = kPi - angle;
    return y < 0.0 ? -angle : angle;
}

inline double Hypot(double x, double y) { return std::sqrt(x * x + y * y); }
inline double Clip(double x, double low = 0.0, double high = 1.0) { return std::clamp(x, low, high); }

/// 0 up to `a`, 1 from `b` on, soft between; a step where the two are the same.
inline double Smooth(double x, double a, double b) {
    if (b - a < 1e-12) return x < a ? 0.0 : 1.0;
    const double t = Clip((x - a) / (b - a));
    return t * t * (3.0 - 2.0 * t);
}

/// `angle` brought to -half a turn .. half a turn.
inline double Turned(double angle) { return angle - kTurn * std::floor(angle / kTurn + 0.5); }

struct Rgb {
    double r = 0, g = 0, b = 0;
};
inline Rgb operator+(Rgb a, Rgb b) { return {a.r + b.r, a.g + b.g, a.b + b.b}; }
inline Rgb operator-(Rgb a, Rgb b) { return {a.r - b.r, a.g - b.g, a.b - b.b}; }
inline Rgb operator*(Rgb a, Rgb b) { return {a.r * b.r, a.g * b.g, a.b * b.b}; }
inline Rgb operator*(Rgb a, double k) { return {a.r * k, a.g * k, a.b * k}; }
inline Rgb Mix(Rgb a, Rgb b, double k) { return a + (b - a) * k; }

}  // namespace uzp::eyes
