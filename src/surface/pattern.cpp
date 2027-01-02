#include "surface/pattern.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <map>
#include <mutex>
#include <numbers>
#include <numeric>

#include "surface/panels.h"
#include "surface/scatter.h"

namespace uzp::surface {

namespace {

using uv::Vec2;

constexpr double kWhole = 0.93;            ///< of one that is called whole: its edge is a few texels wide
constexpr std::int64_t kMostAround = 6;    ///< steps that one may reach over the next ones
constexpr std::size_t kMostScattered = 50000;

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }
double Radians(double degrees) { return degrees * std::numbers::pi / 180.0; }
Vec2 Turn(Vec2 v, double cosine, double sine) { return {v.x * cosine - v.y * sine, v.x * sine + v.y * cosine}; }

bool On(const Ground& ground, std::uint32_t size, double u, double v) {
    if (ground.empty()) return true;
    const auto at = [&](double x) { return static_cast<std::size_t>(std::clamp(std::floor(x * size), 0.0, size - 1.0)); };
    return ground[at(1.0 - v) * size + at(u)] != 0;
}

/// The triangles that show the ground, also the ones too small for a texel of their own.
std::vector<std::int32_t> Grounded(const Surface& surface, std::int32_t material, const Ground& ground, const Texels& texels) {
    std::vector<char> on(surface.triangles.size());
    for (const std::uint32_t texel : texels.covered) {
        if (ground.empty() || ground[texel]) on[U(texels.triangle[texel])] = 1;
    }
    std::vector<std::int32_t> out;
    for (std::size_t t = 0; t < on.size(); ++t) {
        if (surface.material[t] != material) continue;
        const auto& uv = surface.uv[t];
        if (on[t] || On(ground, texels.size, (uv[0].u + uv[1].u + uv[2].u) / 3.0, (uv[0].v + uv[1].v + uv[2].v) / 3.0)) out.push_back(static_cast<std::int32_t>(t));
    }
    return out;
}

/// One of a grid: where its middle is in the plane of its part, turned with the grid, in centimetres.
struct Cell {
    std::int64_t column = 0, row = 0;
    const Alpha* alpha = nullptr;
    double x = 0.0, y = 0.0, size = 1.0, depth = 1.0, cosine = 1.0, sine = 0.0;
};

struct Grid {
    const Pattern& pattern;
    double across = 0.0, up = 0.0;  ///< a step, centimetres
    double reach = 0.0;             ///< of the largest one from its middle
    double shares = 0.0;

    explicit Grid(const Pattern& given) : pattern(given), across((*given.step_mm)[0] / 10.0), up((*given.step_mm)[1] / 10.0) {
        for (const auto& [alpha, share] : given.alphas) {
            shares += share;
            reach = std::max(reach, std::hypot(alpha->width_mm, alpha->length_mm) / 20.0 * given.size * (1.0 + given.vary.size));
        }
    }

    /// The one at a place of the grid of part `part`, when it has one.
    [[nodiscard]] std::optional<Cell> At(std::size_t part, std::int64_t column, std::int64_t row) const {
        const std::uint64_t place = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(column)) << 32) | static_cast<std::uint32_t>(row);
        const auto random = [&](std::uint64_t what) { return Random(pattern.seed, place, 16 * part + what); };
        const auto both = [&](std::uint64_t what) { return 2.0 * random(what) - 1.0; };
        if (pattern.amount < 1.0 && random(0) >= pattern.amount) return std::nullopt;
        Cell cell;
        cell.column = column, cell.row = row;
        double left = random(1) * shares;
        for (const auto& [alpha, share] : pattern.alphas) {
            if (share <= 0.0) continue;
            cell.alpha = alpha.get();
            if ((left -= share) < 0.0) break;
        }
        cell.x = (static_cast<double>(column) + (row & 1 ? pattern.shift : 0.0)) * across + both(2) * pattern.vary.place / 10.0;
        cell.y = static_cast<double>(row) * up + both(3) * pattern.vary.place / 10.0;
        cell.size = pattern.size * (1.0 + both(4) * pattern.vary.size);
        cell.depth = pattern.depth * (1.0 + both(5) * pattern.vary.depth);
        const double turn = Radians(both(6) * pattern.vary.turn);
        cell.cosine = std::cos(turn), cell.sine = std::sin(turn);
        return cell;
    }

    /// Every one that may be within `far` of `p`, a row after the other from below.
    template <typename F>
    void Around(std::size_t part, Vec2 p, double far, F&& f) const {
        const double wide = reach + far + pattern.vary.place / 10.0;
        const auto low = static_cast<std::int64_t>(std::ceil((p.y - wide) / up)), high = static_cast<std::int64_t>(std::floor((p.y + wide) / up));
        for (std::int64_t row = low; row <= high; ++row) {
            const double moved = row & 1 ? pattern.shift * across : 0.0;
            const auto first = static_cast<std::int64_t>(std::ceil((p.x - moved - wide) / across)), last = static_cast<std::int64_t>(std::floor((p.x - moved + wide) / across));
            for (std::int64_t column = first; column <= last; ++column) {
                if (const std::optional<Cell> cell = At(part, column, row)) f(*cell);
            }
        }
    }
};

/// Where `p` is in the picture of `cell`, millimetres from its middle at its true size.
Vec2 InPicture(const Cell& cell, Vec2 p) { return Turn({p.x - cell.x, p.y - cell.y}, cell.cosine, -cell.sine) * (10.0 / cell.size); }

}  // namespace

PatternSheet LayPattern(const Surface& surface, std::int32_t material, const Ground& ground, const Pattern& pattern, std::uint32_t size) {
    const auto refuse = [&](const std::string& what) { throw SurfaceError(pattern.name + ": " + what); };
    const Texels texels = Rasterize(surface, material, size);
    const std::vector<std::int32_t> triangles = Grounded(surface, material, ground, texels);
    if (triangles.empty()) refuse("its region has no texel on this mesh");

    std::optional<Grid> grid;
    if (pattern.step_mm) {
        grid.emplace(pattern);
        if (2.0 * (grid->reach + pattern.vary.place / 10.0) > static_cast<double>(2 * kMostAround) * std::min(grid->across, grid->up)) {
            refuse("its 'step' is so small that each one lies over more than " + std::to_string(kMostAround) + " of the next ones");
        }
    }

    Panels panels = LayFlat(surface, triangles, pattern.up, pattern.even_cm);
    const double cosine = std::cos(Radians(pattern.turn)), sine = std::sin(Radians(pattern.turn));
    for (std::array<Vec2, 3>& corners : panels.flat) {
        for (Vec2& c : corners) c = Turn(c, cosine, -sine);
    }
    for (std::array<Vec2, 3>& bends : panels.curve) {
        for (Vec2& c : bends) c = Turn(c, cosine, -sine);
    }
    PatternSheet out;
    out.parts = panels.parts, out.stretch = panels.stretch, out.seams_cm = panels.seams_cm;
    const auto &flat = panels.flat, &curve = panels.curve;
    const std::vector<std::int32_t>& part_of = panels.part;
    const std::vector<double>& side = panels.side;

    const auto place = [&](std::uint32_t texel, std::size_t t) {
        const std::array<double, 3> w = texels.Weights(surface, texel);
        Vec2 at;
        for (std::size_t k = 0; k < 3; ++k) at = at + flat[t][k] * w[k] + curve[t][k] * (4.0 * std::max(w[k], 0.0) * std::max(w[(k + 1) % 3], 0.0));
        return at;
    };
    const auto shown = [&](std::uint32_t texel) { return (ground.empty() || ground[texel]) && part_of[U(texels.triangle[texel])] >= 0 && side[U(texels.triangle[texel])] > 0.0; };

    // Which single ones lie on the ground with all of them, or with a part: the ellipse in the picture, counted in texels.
    std::map<std::array<std::int64_t, 3>, double> found;
    if (grid) {
        std::mutex gate;
        std::map<std::array<std::int64_t, 3>, std::int64_t> area;  // whole numbers: the same sum in any order
        constexpr double kUnit = 1 << 30;
        ForRanges(texels.covered.size(), [&](std::size_t first, std::size_t last) {
            std::map<std::array<std::int64_t, 3>, std::int64_t> mine;
            for (std::size_t i = first; i < last; ++i) {
                const std::uint32_t texel = texels.covered[i];
                if (!shown(texel)) continue;
                const std::size_t t = U(texels.triangle[texel]), part = U(part_of[t]);
                const auto& uv = surface.uv[t];
                const double sheet = std::abs((uv[1].u - uv[0].u) * (uv[2].v - uv[0].v) - (uv[2].u - uv[0].u) * (uv[1].v - uv[0].v));
                if (!(sheet > 0.0)) continue;
                const double one = std::abs(Cross(flat[t][1] - flat[t][0], flat[t][2] - flat[t][0])) / sheet / (static_cast<double>(size) * size);
                const Vec2 p = place(texel, t);
                grid->Around(part, p, 0.0, [&](const Cell& cell) {
                    const Vec2 at = InPicture(cell, p);
                    const double x = 2.0 * at.x / cell.alpha->width_mm, y = 2.0 * at.y / cell.alpha->length_mm;
                    if (x * x + y * y > 1.0) return;
                    const double all = std::numbers::pi / 400.0 * cell.alpha->width_mm * cell.alpha->length_mm * cell.size * cell.size;
                    mine[{static_cast<std::int64_t>(part), cell.column, cell.row}] += std::llround(kUnit * one / all);
                });
            }
            const std::scoped_lock lock(gate);
            for (const auto& [key, sum] : mine) area[key] += sum;
        });
        for (const auto& [key, sum] : area) {
            const double share = static_cast<double>(sum) / kUnit;
            if (!pattern.whole || share >= kWhole) found[key] = share;
        }
        out.placed = found.size();
        if (found.empty()) refuse("none of them fits into its region");
    }

    StampSheet& sheet = out.sheet;
    sheet.size = size;
    sheet.mm.resize(std::size_t{size} * size), sheet.cover.resize(sheet.mm.size()), sheet.relief.resize(sheet.mm.size());
    const Alpha& tile = *pattern.alphas.front().first;
    ForRanges(texels.covered.size(), [&](std::size_t first, std::size_t last) {
        std::vector<Cell> near;
        for (std::size_t i = first; i < last; ++i) {
            const std::uint32_t texel = texels.covered[i];
            const std::size_t t = U(texels.triangle[texel]);
            if (part_of[t] < 0 || !(side[t] > 0.0)) continue;
            const double wide = side[t] / size;
            const Vec2 middle = place(texel, t);
            near.clear();
            if (grid) {
                grid->Around(U(part_of[t]), middle, wide, [&](const Cell& cell) {
                    if (!pattern.whole || found.contains({part_of[t], cell.column, cell.row})) near.push_back(cell);
                });
                if (near.empty()) continue;
            }
            Print sum{};
            for (int a = 0; a < 16; ++a) {
                const Vec2 p = middle + Vec2{(a % 4 + 0.5) / 4.0 - 0.5, (a / 4 + 0.5) / 4.0 - 0.5} * wide;
                Print print{};
                if (!grid) {
                    print = tile.At(p.x * 10.0 / pattern.size, p.y * 10.0 / pattern.size, wide * 2.5 / pattern.size, true, true);
                    print.mm *= pattern.size * pattern.depth;
                }
                for (const Cell& cell : near) {
                    const Vec2 at = InPicture(cell, p);
                    Print next = cell.alpha->At(at.x, at.y, wide * 2.5 / cell.size, false, false);
                    next.mm *= cell.size * cell.depth;
                    print = Over(print, next, pattern.overlap);
                }
                sum.mm += print.mm / 16.0, sum.cover += print.cover / 16.0;
            }
            sheet.mm[texel] = static_cast<float>(sum.mm), sheet.cover[texel] = static_cast<float>(sum.cover);
            sheet.relief[texel] = static_cast<float>(sum.mm * 10.0 / side[t]);
        }
    });
    std::size_t count = 0;
    float deep = 0.0f;
    for (const std::uint32_t texel : texels.covered) {
        if (!shown(texel) || !(sheet.cover[texel] > 0.0f)) continue;
        ++count;
        deep = std::max(deep, std::abs(sheet.relief[texel]));
        sheet.texel_mm = std::max(sheet.texel_mm, side[U(texels.triangle[texel])] / size * 10.0);
    }
    sheet.texels = {count};
    sheet.Deep(pattern.name, deep);
    sheet.Pad(texels);
    return out;
}

std::vector<Stamp> Scatter(const Surface& surface, std::int32_t material, const Ground& ground, const Pattern& pattern, double apart_mm, std::uint32_t size) {
    const std::vector<std::int32_t> triangles = Grounded(surface, material, ground, Rasterize(surface, material, size));
    std::vector<double> until;
    double area = 0.0;
    for (const std::int32_t t : triangles) {
        const auto [a, b, c] = surface.Corners(U(t));
        until.push_back(area += Length(Cross(b - a, c - a)) / 2.0);
    }
    const double apart = apart_mm / 10.0;
    // As close as they may lie, discs that do not touch leave a little less than half of a plane empty; twenty tries a place find nearly all.
    const double tries = 20.0 * area / (apart * apart);
    if (!(area > 0.0)) throw SurfaceError(pattern.name + ": its region has no texel on this mesh");
    if (tries > 20.0 * static_cast<double>(kMostScattered)) {
        throw SurfaceError(std::format("{}: 'apart' is too small: this region would take about {:.0f} of them, and {} is the most", pattern.name, area / (apart * apart), kMostScattered));
    }
    std::vector<Vec3> points, facing;
    std::vector<std::int32_t> candidates;
    for (std::uint64_t i = 0; static_cast<double>(i) < std::ceil(tries); ++i) {
        const double at = Random(pattern.seed, i, 1) * area;
        const std::size_t n = std::min<std::size_t>(static_cast<std::size_t>(std::ranges::upper_bound(until, at) - until.begin()), triangles.size() - 1);
        const double root = std::sqrt(Random(pattern.seed, i, 2)), v = Random(pattern.seed, i, 3);
        const std::array<double, 3> w{1.0 - root, root * (1.0 - v), root * v};
        const auto& uv = surface.uv[U(triangles[n])];
        if (!On(ground, size, w[0] * uv[0].u + w[1] * uv[1].u + w[2] * uv[2].u, w[0] * uv[0].v + w[1] * uv[1].v + w[2] * uv[2].v)) continue;
        candidates.push_back(static_cast<std::int32_t>(points.size()));
        const std::array<Vec3, 3> corners = surface.Corners(U(triangles[n]));
        points.push_back(Blend(corners, w));
        facing.push_back(Unit(Cross(corners[1] - corners[0], corners[2] - corners[0])));
    }
    double shares = 0.0;
    for (const auto& [alpha, share] : pattern.alphas) shares += share;
    std::vector<Stamp> out;
    for (const std::int32_t point : Apart(points, candidates, apart, pattern.seed)) {
        const auto random = [&](std::uint64_t what) { return Random(pattern.seed, static_cast<std::uint64_t>(point), 16 + what); };
        const auto both = [&](std::uint64_t what) { return 2.0 * random(what) - 1.0; };
        if (pattern.amount < 1.0 && random(0) >= pattern.amount) continue;
        Stamp stamp;
        stamp.name = pattern.name, stamp.may_miss = true;
        double left = random(1) * shares;
        for (const auto& [alpha, share] : pattern.alphas) {
            if (share <= 0.0) continue;
            stamp.alpha = alpha;
            if ((left -= share) < 0.0) break;
        }
        stamp.at = points[U(point)], stamp.up = pattern.up;
        // Where the surface faces that way, as on a shoulder, any other will do.
        const Vec3 out_of = facing[U(point)];
        if (Length(Cross(Unit(stamp.up), out_of)) < 0.1) stamp.up = std::abs(out_of.x) < 0.5 ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 0.0, 1.0};
        stamp.size = pattern.size * (1.0 + both(2) * pattern.vary.size);
        stamp.depth = pattern.depth * (1.0 + both(3) * pattern.vary.depth);
        stamp.turn = pattern.turn + both(4) * pattern.vary.turn;
        out.push_back(std::move(stamp));
    }
    if (out.empty()) throw SurfaceError(pattern.name + ": none of them found a place in its region");
    return out;
}

}  // namespace uzp::surface
