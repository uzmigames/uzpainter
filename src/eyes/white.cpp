#include "eyes/white.h"

#include <array>
#include <ranges>

namespace uzp::eyes {

namespace {

enum Stream : std::uint64_t { kSkin = 200, kDeep, kTrunks, kVeins, kCapillaries, kFringe };

constexpr double kStep = 0.014;  ///< between two points of a vessel

struct Vessel {
    std::vector<Knot> knots;
};

/// What a vessel and the ones that fork from it have in common.
struct Habit {
    double bends, pull;  ///< how much it winds, and how strongly it is drawn to the iris
    double thins;        ///< how much of its width is gone at its end
    std::size_t least, most;  ///< forks
};
constexpr Habit kDeepHabit{0.30, 0.9, 0.62, 2, 5}, kTrunkHabit{0.42, 0.85, 0.50, 4, 7}, kVeinHabit{0.60, 0.55, 0.62, 2, 5};

class Vessels {
public:
    Vessels(const Settings& settings, double far) : s_(settings), far_(far), near_(std::min(1.0, (far - 1.0) / 2.2)) {}

    void Grow() {
        Random deep = Chance(kDeep), trunk = Chance(kTrunks), vein = Chance(kVeins), fine = Chance(kCapillaries), fringe = Chance(kFringe);
        const auto below = static_cast<std::int64_t>(static_cast<double>(s_.veins) * 0.30);
        for (std::int64_t i = 0; i < below; ++i) {
            const double strong = deep.Between(0.35, 0.60), wide = 0.030 * Exp(deep.Normal(0, 0.38));
            Enter(deep, wide, strong, s_.old * 0.85 + Rgb{0.02, 0.02, 0.07}, kDeepHabit, 1, deep_, -1);
        }
        for (std::int64_t i = 0; i < s_.trunks; ++i) {
            const double strong = trunk.Between(0.80, 1.0), wide = trunk.Between(0.042, 0.064);
            const Rgb tint = Colour(trunk) * 0.92;
            Enter(trunk, wide, strong, tint, kTrunkHabit, 3, trunks_, static_cast<int>(i % 2));
        }
        for (std::int64_t i = below; i < s_.veins; ++i) {
            const double strong = vein.Between(0.55, 1.0), wide = 0.0175 * Exp(vein.Normal(0, 0.38));
            const Rgb tint = Colour(vein);
            Enter(vein, wide, strong, tint, kVeinHabit, 3, veins_, -1);
        }
        Capillaries(fine);
        Fringe(fringe);
    }

    void Lay(Sheet& sheet, const Warp& warp) const {
        const double much = std::min(0.45 + 0.65 * s_.blood, 1.0);
        const auto lay = [&](const std::vector<Vessel>& vessels, double dent, double shine) {
            std::vector<Thread> threads;
            // A vessel lies over its own forks, so no dark side of a fork crosses it.
            for (const Vessel& vessel : std::views::reverse(vessels)) {
                Thread thread{vessel.knots, dent, true, shine};
                for (Knot& knot : thread.knots) knot.strong *= much;
                threads.push_back(std::move(thread));
            }
            eyes::Lay(sheet, threads, &warp);
        };
        lay(deep_, 0.15, 0.0);
        // They lie under a milky skin.
        const double blur = 5.0 * static_cast<double>(sheet.side) / 2048.0;
        Blur(sheet.colour, sheet.side, 3, blur);
        Blur(sheet.high, sheet.side, 1, blur * 1.6);
        Blur(sheet.cover, sheet.side, 1, blur * 1.6);
        for (float& high : sheet.high) high *= 0.5f;
        lay(capillaries_, 0.10, 0.0);
        lay(veins_, 0.42, 0.20);
        lay(trunks_, 0.55, 0.18);
    }

private:
    Random Chance(std::uint64_t stream) const { return {static_cast<std::uint64_t>(s_.seed), stream}; }

    Rgb Colour(Random& chance) const {
        const double old = Pow(chance.Unit(), 1.3), pale = Pow(chance.Unit(), 1.3);
        return Mix(Mix(s_.fresh, s_.old, old * 0.8), s_.faded, pale * 0.45);
    }
    /// Vessels end before the iris.
    double Shows(const Knot& knot) const { return Smooth(Hypot(knot.x, knot.y), 1.02, 1.02 + 0.26 * near_); }

    /// Bends whose length follows the width: thick vessels swing wide, thin ones shiver.
    static std::vector<double> Bends(Random& chance, std::size_t count, double wave, double much) {
        const std::vector<double> wide = Winding(chance, count, wave / kStep), quick = Winding(chance, count, wave / kStep * 0.36);
        std::vector<double> out(count);
        for (std::size_t i = 0; i < count; ++i) out[i] = (wide[i] * 0.75 + quick[i] * 0.45) * much;
        return out;
    }

    /// A path that goes the way `angle`, winds, is drawn to the iris, and turns aside before it.
    static std::vector<Knot> Walk(double x, double y, double angle, const std::vector<double>& bends, double pull, double stop, double aside) {
        std::vector<Knot> path;
        for (const double bend : bends) {
            Knot knot;
            knot.x = x;
            knot.y = y;
            path.push_back(knot);
            const double r = Hypot(x, y);
            if (r < stop) break;
            angle += Turned(Atan2(-y, -x) - angle) * pull * kStep * (r > stop + aside ? 1.0 : -1.2);
            x += Cos(angle + bend) * kStep;
            y += Sin(angle + bend) * kStep;
        }
        return path;
    }

    /// `side`: 0 or 1 enters at that corner, -1 anywhere, mostly at the corners.
    void Enter(Random& chance, double wide, double strong, Rgb tint, const Habit& habit, int forks, std::vector<Vessel>& into, int side) {
        const double pick = chance.Unit(), corner = side < 0 ? (chance.Unit() < 0.5 ? 0.0 : kPi) : side * kPi;
        const bool sideways = side >= 0 || pick < 0.72;
        const double angle = sideways ? corner + chance.Normal(0, side < 0 ? 0.40 : 0.26) : chance.Between(0, kTurn);
        const double r = far_ * chance.Between(sideways ? 0.80 : 0.60, 0.98);
        const double off = chance.Normal(0, side < 0 ? 0.45 : 0.30), reach = chance.Between(0.75, 1.35) * (far_ - 1.0);
        const double size = wide * s_.vein_width * (sideways ? 1.0 : 0.75) * std::max(near_, 0.6);
        Branch(chance, r * Cos(angle), r * Sin(angle), angle + kPi + off, size, reach, strong, tint, habit, forks, into, true);
    }

    void Branch(Random& chance, double x, double y, double angle, double wide, double reach, double strong, Rgb tint, const Habit& habit, int forks,
                std::vector<Vessel>& into, bool root) {
        const std::size_t count = std::max<std::size_t>(static_cast<std::size_t>(reach / kStep), 6);
        const std::vector<double> bends = Bends(chance, count, 0.030 + wide * 4.0, habit.bends);
        const double stop = 1.02 + near_ * chance.Between(0.04, 0.20);
        std::vector<Knot> path = Walk(x, y, angle, bends, habit.pull, stop, 0.35 * near_);
        const std::vector<double> swell = Winding(chance, count, 6.0), fades = Winding(chance, count, 9.0);
        // By the points it has, not by those it was given: a path that stops at the iris must thin out there too.
        const double last = static_cast<double>(std::max<std::size_t>(path.size(), 2) - 1);
        for (std::size_t i = 0; i < path.size(); ++i) {
            const double k = static_cast<double>(i) / last, shows = Shows(path[i]), comes = root ? Smooth(k, 0.0, 0.12) : 1.0;
            const double ends = std::sqrt(1.0 - Pow(k, 3.0)) * (0.45 + 0.55 * shows) * (0.55 + 0.45 * comes);
            path[i].wide = wide * (1.0 - habit.thins * k) * (0.18 + 0.82 * ends) * Clip(1.0 + 0.14 * swell[i], 0.4, 1.6);
            path[i].strong = Clip(strong * (1.0 - Pow(k, 2.2)) * shows * comes * Clip(1.0 + 0.18 * fades[i], 0.3, 1.2));
            path[i].colour = tint;
        }
        into.push_back({path});
        if (forks == 0 || path.size() <= 12) return;
        const std::size_t many = habit.least + chance.Below(habit.most - habit.least + 1), first = path.size() / 10;
        for (std::size_t n = 0; n < many; ++n) {
            const std::size_t at = std::max<std::size_t>(first + chance.Below(path.size() - 2 - first), 1);
            const double way = Atan2(path[at + 1].y - path[at - 1].y, path[at + 1].x - path[at - 1].x), side = chance.Sign();
            const double turn = side * chance.Between(0.35, 0.95), size = path[at].wide * chance.Between(0.42, 0.78);
            const double length = reach * (1.0 - static_cast<double>(at) / last * 0.6) * chance.Between(0.35, 0.75);
            const double force = path[at].strong * chance.Between(0.7, 1.0), shade = chance.Between(0.92, 1.08);
            Branch(chance, path[at].x, path[at].y, way + turn, size, length, force, tint * shade, kVeinHabit, forks - 1, into, false);
        }
    }

    /// They leave a vessel at any place and wander off.
    void Capillaries(Random& chance) {
        const std::size_t roots = veins_.size() + trunks_.size();
        for (std::int64_t i = 0; roots > 0 && i < s_.capillaries; ++i) {
            const std::size_t from = chance.Below(roots);
            const std::vector<Knot>& root = (from < veins_.size() ? veins_[from] : trunks_[from - veins_.size()]).knots;
            const Knot start = root[chance.Below(root.size())];
            const auto count = static_cast<std::size_t>(chance.Between(0.12, 0.60) / kStep);
            const double angle = chance.Between(0, kTurn), wide = chance.Between(0.0038, 0.0070), strong = chance.Between(0.18, 0.55);
            const Rgb tint = Colour(chance);
            std::vector<Knot> path = Walk(start.x, start.y, angle, Bends(chance, count, 0.030, 0.9), 0.5, 1.03, 0.35 * near_);
            for (std::size_t k = 0; k < path.size(); ++k) {
                const double x = static_cast<double>(k) / static_cast<double>(std::max<std::size_t>(path.size(), 2) - 1);
                path[k].wide = wide * (1.0 - 0.6 * x);
                path[k].strong = strong * (1.0 - x * x * x) * Shows(path[k]);
                path[k].colour = tint;
            }
            capillaries_.push_back({std::move(path)});
        }
    }

    /// The very fine and weak ones beside the iris, where the others have ended: most go to the rim, some along it.
    void Fringe(Random& chance) {
        const std::int64_t count = s_.capillaries / 5;
        for (std::int64_t i = 0; i < count; ++i) {
            const double at = chance.Between(0, kTurn), r = 1.08 + near_ * chance.Between(0.10, 0.75), strong = chance.Between(0.42, 0.75);
            const double angle = at + kPi + chance.Normal(0, 0.75), wide = chance.Between(0.0042, 0.0072);
            const auto points = static_cast<std::size_t>(chance.Between(0.12, 0.42) / kStep);
            const Rgb tint = Mix(Colour(chance), s_.faded, 0.35);
            std::vector<Knot> path = Walk(r * Cos(at), r * Sin(at), angle, Bends(chance, points, 0.035, 0.75), 0.5, 1.045, 0.05);
            for (std::size_t k = 0; k < path.size(); ++k) {
                const double x = static_cast<double>(k) / static_cast<double>(std::max<std::size_t>(path.size(), 2) - 1);
                path[k].wide = wide * (1.0 - 0.5 * x);
                path[k].strong = strong * Smooth(x, 0.0, 0.25) * (1.0 - x * x * x) * Smooth(Hypot(path[k].x, path[k].y), 1.02, 1.10);
                path[k].colour = tint;
            }
            capillaries_.push_back({std::move(path)});
        }
    }

    const Settings& s_;
    double far_, near_;  ///< the edge of the picture along the ball; how much room the white has beside the iris
    std::vector<Vessel> deep_, veins_, trunks_, capillaries_;
};

}  // namespace

White PaintWhite(const Settings& s, const Warp& warp, std::size_t side, double scale) {
    White out;
    Sheet& sheet = out.sheet;
    const std::size_t texels = side * side;
    sheet.side = side;
    sheet.scale = scale;
    for (Plane* plane : {&sheet.x, &sheet.y, &sheet.high, &sheet.cover, &out.relief, &out.rough}) plane->assign(texels, 0.0f);
    sheet.colour.assign(texels * 3, 0.0f);

    // Noise measured along the ball, not in the picture, by the size of its spots in half widths of the iris.
    Random chance(static_cast<std::uint64_t>(s.seed), kSkin);
    constexpr std::array<double, 5> kSizes{0.9, 0.4, 0.17, 0.07, 0.03};
    std::vector<Lattice> noises;
    for (const double size : kSizes) {
        const std::size_t points = static_cast<std::size_t>(2.2 * warp.far() / size) + 8;
        noises.emplace_back(chance, points, points, false);
    }
    const auto noise = [&](std::size_t i, double x, double y) {
        const double off = warp.far() * 1.05;
        return double{noises[i].At((x + off) / kSizes[i] + 3.3, (y + off) / kSizes[i] + 3.3)};
    };
    ForRows(side, [&](std::size_t row) {
        const double v = (static_cast<double>(side) / 2.0 - static_cast<double>(row) - 0.5) / scale;
        for (std::size_t column = 0; column < side; ++column) {
            const std::size_t at = row * side + column;
            const double u = (static_cast<double>(column) + 0.5 - static_cast<double>(side) / 2.0) / scale, r = Hypot(u, v);
            const double k = r > 1e-9 ? warp.ToBall(r) / r : 1.0, x = u * k, y = v * k;
            sheet.x[at] = static_cast<float>(x);
            sheet.y[at] = static_cast<float>(y);
            if (r < 0.80) continue;  // under the iris
            const double n9 = noise(0, x, y), n4 = noise(1, x, y), n17 = noise(2, x, y), n07 = noise(3, x, y), n03 = noise(4, x, y);
            Rgb c = s.white * (1.0 + 0.050 * n9 + 0.035 * n4 + 0.022 * n17 + 0.016 * n07);
            // Yellow fat beside the iris and in patches, then where the dark coat shows through, then blood in the skin.
            const double beside = (std::abs(x) - 1.45) / 0.32, level = y / 0.42;
            c = Mix(c, c * Rgb{0.99, 0.91, 0.72}, Smooth(n4 * 0.5 + n17 * 0.35 + 1.5 * Exp(-beside * beside - level * level) - 0.35, 0.0, 1.2) * s.age * 0.6);
            c = Mix(c, c * Rgb{0.88, 0.93, 1.00}, Smooth(-n4 - 0.4 * n17, 0.0, 1.2) * 0.55);
            c = Mix(c, c * Rgb{1.0, 0.78, 0.74}, Smooth(n17 * 0.4 + n9 * 0.7 + n07 * 0.25, -0.7, 1.6) * (0.20 + 0.45 * s.blood));
            // Up to the rim the colour is a little uneven too: warmer here, greyer there.
            const double by_rim = 1.0 - Smooth(Hypot(x, y), 1.15, 1.50), uneven = Clip(0.55 * n17 + 0.45 * n4 + 0.35 * n07, -1.0, 1.0) * by_rim;
            c = c * Rgb{1.0 + 0.035 * uneven, 1.0 - 0.015 * uneven, 1.0 - 0.060 * uneven};
            const double corner = Pow(Smooth(Hypot(x, 0.30 * y) + 0.20 * n9 + 0.10 * n4, 1.25, std::max(warp.far() * 0.80, 1.4)), 1.2);
            c = Mix(c, s.corner * (1.0 + 0.08 * n17), corner * (0.55 + 0.35 * s.blood));
            sheet.colour[at * 3] = static_cast<float>(c.r);
            sheet.colour[at * 3 + 1] = static_cast<float>(c.g);
            sheet.colour[at * 3 + 2] = static_cast<float>(c.b);
            out.relief[at] = static_cast<float>(0.0050 * n17 + 0.0022 * n07 + 0.0008 * n03 + 0.0100 * n4);
            out.rough[at] = static_cast<float>(0.17 + 0.05 * n17 + 0.03 * n07);
        }
    });

    Vessels vessels(s, warp.far());
    vessels.Grow();
    vessels.Lay(sheet, warp);

    // The skin round the vessels is flushed, and the seam at the iris is darker.
    Plane flush = sheet.cover;
    Blur(flush, side, 1, 14.0 * static_cast<double>(side) / 2048.0);
    ForRows(texels / side, [&](std::size_t row) {
        for (std::size_t at = row * side; at < (row + 1) * side; ++at) {
            const double red = Clip(double{flush[at]} * 1.3) * (0.25 + 0.45 * s.blood), seam = (Hypot(sheet.x[at], sheet.y[at]) - 1.0) / 0.11;
            const double dim = 1.0 - 0.22 * Exp(-std::min(seam * seam, 50.0));
            sheet.colour[at * 3] *= static_cast<float>(dim);
            sheet.colour[at * 3 + 1] *= static_cast<float>(dim * (1.0 - 0.30 * red));
            sheet.colour[at * 3 + 2] *= static_cast<float>(dim * (1.0 - 0.34 * red));
            out.relief[at] += sheet.high[at] * 0.45f;
            out.rough[at] -= sheet.cover[at] * 0.04f;
        }
    });
    return out;
}

}  // namespace uzp::eyes
