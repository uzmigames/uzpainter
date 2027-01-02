#include "surface/stamps.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <functional>
#include <limits>
#include <numbers>
#include <queue>
#include <unordered_map>
#include <utility>

#include "export/png_writer.h"
#include "mesh/mask_image.h"
#include "surface/placing.h"

namespace uzp::surface {

namespace {

using Flat = std::array<double, 2>;  ///< in the plane of the picture, centimetres from its middle

constexpr double kFade = 10.0;         ///< degrees over which a print ends before `bend`
constexpr double kMostStretch = 1.5;   ///< of an edge in the plane, or the triangle joins two ends that do not meet
constexpr std::uint32_t kPadding = 16; ///< texels around the islands

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }
double Cos(double degrees) { return std::cos(degrees * std::numbers::pi / 180.0); }

/// How far the middle of the picture is from the way between `a` and `b`.
double FromMiddle(const Flat& a, const Flat& b) {
    const double x = b[0] - a[0], y = b[1] - a[1], length = x * x + y * y;
    const double s = length > 0.0 ? std::clamp(-(a[0] * x + a[1] * y) / length, 0.0, 1.0) : 0.0;
    return std::hypot(a[0] + s * x, a[1] + s * y);
}

/// The surface around a foot, laid flat.
struct Unfolded {
    struct Triangle {
        std::int32_t triangle = 0;
        std::array<Flat, 3> corners{};
    };
    std::vector<Triangle> triangles;
};

/// Unfolds what hangs together with the foot, within `radius` and turned away from it by less than `bend` degrees.
Unfolded Unfold(const Surface& surface, const Skin& skin, const Foot& foot, double radius, double bend) {
    struct Next {
        double distance = 0.0;
        std::int32_t point = 0;
        Flat place{};
        bool operator<(const Next& other) const { return distance > other.distance; }
    };
    const double least = bend >= 180.0 ? -2.0 : Cos(bend);
    const auto taken = [&](std::size_t t) { return t == foot.triangle || Dot(skin.facing[t], foot.normal) > least; };
    std::unordered_map<std::int32_t, Flat> placed;
    std::priority_queue<Next> queue;

    // The third corner of a triangle, from the other two: its corners go round one way, seen from outside.
    const auto look = [&](std::size_t t) {
        const Tri& tri = surface.triangles[t];
        for (int k = 0; k < 3; ++k) {
            const std::int32_t a = tri[static_cast<std::size_t>(k)], b = tri[static_cast<std::size_t>((k + 1) % 3)], c = tri[static_cast<std::size_t>((k + 2) % 3)];
            const auto pa = placed.find(a), pb = placed.find(b);
            if (pa == placed.end() || pb == placed.end() || placed.contains(c) || FromMiddle(pa->second, pb->second) > radius) continue;
            const Vec3 edge = surface.points[U(b)] - surface.points[U(a)], side = surface.points[U(c)] - surface.points[U(a)];
            const double length = Length(edge), flat = std::hypot(pb->second[0] - pa->second[0], pb->second[1] - pa->second[1]);
            if (!(length > 0.0) || !(flat > 0.0)) continue;
            const Vec3 along = edge * (1.0 / length);
            const double s = Dot(side, along), high = Length(side - along * s);
            const double way = Dot(Cross(edge, side), skin.facing[t]) >= 0.0 ? 1.0 : -1.0;
            const double x = (pb->second[0] - pa->second[0]) / flat, y = (pb->second[1] - pa->second[1]) / flat;
            const Flat place{pa->second[0] + s * x - way * high * y, pa->second[1] + s * y + way * high * x};
            queue.push({std::hypot(place[0], place[1]), c, place});
        }
    };

    // The triangle of the foot lies in the plane as it is.
    const Vec3 out = skin.facing[foot.triangle];
    const Vec3 x = Unit(foot.x - out * Dot(foot.x, out)), y = Cross(out, x);
    for (const std::int32_t point : surface.triangles[foot.triangle]) {
        const Vec3 d = surface.points[U(point)] - foot.at;
        placed[point] = {Dot(d, x), Dot(d, y)};
    }
    std::vector<std::int32_t> reached{static_cast<std::int32_t>(foot.triangle)};
    std::unordered_map<std::int32_t, bool> seen{{reached.front(), true}};
    const auto spread = [&](std::int32_t point) {
        for (const std::int32_t t : skin.around[U(point)]) {
            if (!taken(U(t))) continue;
            look(U(t));
            if (seen.try_emplace(t, true).second) reached.push_back(t);
        }
    };
    for (const std::int32_t point : surface.triangles[foot.triangle]) spread(point);
    while (!queue.empty()) {
        const Next next = queue.top();
        queue.pop();
        if (placed.try_emplace(next.point, next.place).second) spread(next.point);
    }

    Unfolded result;
    for (const std::int32_t t : reached) {
        Unfolded::Triangle flat{t, {}};
        const Tri& tri = surface.triangles[U(t)];
        bool whole = true;
        for (std::size_t k = 0; k < 3 && whole; ++k) {
            const auto found = placed.find(tri[k]);
            whole = found != placed.end();
            if (whole) flat.corners[k] = found->second;
        }
        for (std::size_t k = 0; k < 3 && whole; ++k) {
            const Flat &a = flat.corners[k], &b = flat.corners[(k + 1) % 3];
            const double length = Length(surface.points[U(tri[(k + 1) % 3])] - surface.points[U(tri[k])]);
            whole = std::hypot(b[0] - a[0], b[1] - a[1]) <= kMostStretch * length;
        }
        if (whole) result.triangles.push_back(flat);
    }
    return result;
}

std::string Grey16(std::uint32_t size, const std::function<double(std::size_t)>& value) {
    exporter::PngImage image{size, size, 1, 16, std::vector<std::uint16_t>(std::size_t{size} * size)};
    ForRanges(image.samples.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t t = first; t < last; ++t) image.samples[t] = static_cast<std::uint16_t>(std::lround(std::clamp(value(t), 0.0, 65535.0)));
    });
    return exporter::EncodePngInBlocks(image);
}

}  // namespace

Print Alpha::At(double x, double y, double dot, bool across, bool along) const {
    std::size_t fit = 0;
    while (fit + 1 < levels.size() && width_mm / levels[fit + 1].width <= dot) ++fit;
    const Level& level = levels[fit];
    const double column = (x / width_mm + 0.5) * level.width - 0.5, row = (0.5 - y / length_mm) * level.height - 0.5;
    const double left = std::floor(column), top = std::floor(row);
    Print sum;
    for (int corner = 0; corner < 4; ++corner) {
        double c = left + (corner & 1), r = top + (corner >> 1);
        const double weight = (1.0 - std::abs(column - c)) * (1.0 - std::abs(row - r));
        if (across) c -= std::floor(c / level.width) * level.width;
        if (along) r -= std::floor(r / level.height) * level.height;
        if (!(c >= 0.0 && r >= 0.0 && c < level.width && r < level.height)) continue;
        const std::size_t at = static_cast<std::size_t>(r) * level.width + static_cast<std::size_t>(c);
        sum.mm += weight * level.mm[at], sum.cover += weight * level.cover[at];
    }
    return sum;
}

Print Over(const Print& below, const Print& above, Overlap rule) {
    const double cover = std::max(below.cover, above.cover);
    switch (rule) {
        case Overlap::sum: return {below.mm + above.mm, cover};
        case Overlap::later: return {above.mm + below.mm * (1.0 - above.cover), cover};
        case Overlap::higher: break;
    }
    return {std::abs(above.mm) >= std::abs(below.mm) ? above.mm : below.mm, cover};
}

Alpha ReadAlpha(std::string_view png, double width_mm, double length_mm, double low_mm, double high_mm) {
    const mesh::ImageRgba16 image = mesh::DecodePng(png);
    if (image.color_type != 0 && image.color_type != 4) throw SurfaceError("the picture of an alpha is grey, with or without an alpha channel");
    Alpha out;
    out.width_mm = width_mm, out.length_mm = length_mm;
    Alpha::Level& whole = out.levels.emplace_back(Alpha::Level{image.width, image.height, {}, {}});
    whole.mm.resize(std::size_t{image.width} * image.height), whole.cover.resize(whole.mm.size());
    for (std::size_t i = 0; i < whole.mm.size(); ++i) {
        whole.cover[i] = static_cast<float>(image.rgba[4 * i + 3]) / 65535.0f;
        whole.mm[i] = whole.cover[i] * static_cast<float>(low_mm + (high_mm - low_mm) * image.rgba[4 * i] / 65535.0);
    }
    while (out.levels.back().width > 1 && out.levels.back().height > 1) {
        const Alpha::Level& fine = out.levels.back();
        Alpha::Level half{fine.width / 2, fine.height / 2, {}, {}};
        half.mm.resize(std::size_t{half.width} * half.height), half.cover.resize(half.mm.size());
        // An odd side leaves no dot out: each of ours is the mean of what lies under it.
        const double across = static_cast<double>(fine.width) / half.width, down = static_cast<double>(fine.height) / half.height;
        for (std::uint32_t r = 0; r < half.height; ++r) {
            for (std::uint32_t c = 0; c < half.width; ++c) {
                double mm = 0.0, cover = 0.0, area = 0.0;
                for (auto y = static_cast<std::uint32_t>(r * down); y < fine.height && y < (r + 1) * down; ++y) {
                    const double high = std::min<double>(y + 1, (r + 1) * down) - std::max<double>(y, r * down);
                    for (auto x = static_cast<std::uint32_t>(c * across); x < fine.width && x < (c + 1) * across; ++x) {
                        const double weight = high * (std::min<double>(x + 1, (c + 1) * across) - std::max<double>(x, c * across));
                        mm += weight * fine.mm[std::size_t{y} * fine.width + x], cover += weight * fine.cover[std::size_t{y} * fine.width + x], area += weight;
                    }
                }
                half.mm[std::size_t{r} * half.width + c] = static_cast<float>(mm / area);
                half.cover[std::size_t{r} * half.width + c] = static_cast<float>(cover / area);
            }
        }
        out.levels.push_back(std::move(half));
    }
    return out;
}

Stamp Mirrored(Stamp stamp) {
    stamp.at.x = -stamp.at.x;
    stamp.up.x = -stamp.up.x;
    stamp.turn = -stamp.turn;
    stamp.flip = !stamp.flip;
    stamp.name += " (the other side)";
    return stamp;
}

StampSheet LayStamps(const Surface& surface, std::int32_t material, const std::vector<Stamp>& stamps, std::uint32_t size, Overlap overlap) {
    const Skin skin(surface, material);
    const NearestPoint nearest = skin.Nearest(surface);
    StampSheet out;
    out.size = size;
    out.mm.resize(std::size_t{size} * size), out.cover.resize(out.mm.size()), out.relief.resize(out.mm.size());
    std::string problems;
    const auto problem = [&](const Stamp& stamp, const std::string& what) { problems += (problems.empty() ? "" : "\n") + stamp.name + ": " + what; };
    std::vector<std::uint32_t> printed(out.mm.size());  // by which stamp last, from 1
    for (std::size_t s = 0; s < stamps.size(); ++s) {
        const Stamp& stamp = stamps[s];
        const Alpha& alpha = *stamp.alpha;
        std::size_t texels = 0;
        out.texels.push_back(0);
        Foot foot;
        try {
            foot = FootAt(surface, skin, nearest, stamp.at, stamp.up, stamp.turn);
        } catch (const SurfaceError& error) {
            problem(stamp, error.what());
            continue;
        }
        const double wide = alpha.width_mm * stamp.size / 20.0, high = alpha.length_mm * stamp.size / 20.0;  // half of it, cm
        const Unfolded flat = Unfold(surface, skin, foot, std::hypot(wide, high), stamp.bend);
        std::vector<std::int32_t> triangles;
        for (const Unfolded::Triangle& each : flat.triangles) triangles.push_back(each.triangle);
        const std::vector<double> sides = SheetSides(surface, triangles);
        float deep = 0.0f;
        for (std::size_t i = 0; i < flat.triangles.size(); ++i) {
            if (!(sides[i] > 0.0)) continue;
            const auto& [triangle, corners] = flat.triangles[i];
            const auto out_of = [&](std::size_t axis, double half) {
                const double a = corners[0][axis], b = corners[1][axis], c = corners[2][axis];
                return std::min({a, b, c}) > half || std::max({a, b, c}) < -half;
            };
            if (out_of(0, wide) || out_of(1, high)) continue;
            const std::size_t t = U(triangle);
            const auto& uv = surface.uv[t];
            const auto range = [&](double a, double b, double c) {
                return std::pair{static_cast<std::int64_t>(std::clamp(std::ceil(std::min({a, b, c}) * size - 0.5), 0.0, static_cast<double>(size))),
                                 static_cast<std::int64_t>(std::clamp(std::floor(std::max({a, b, c}) * size - 0.5), -1.0, size - 1.0))};
            };
            const auto [left, right] = range(uv[0].u, uv[1].u, uv[2].u);
            const auto [top, bottom] = range(1.0 - uv[0].v, 1.0 - uv[1].v, 1.0 - uv[2].v);
            const double texel = sides[i] / size;
            for (std::int64_t row = top; row <= bottom; ++row) {
                for (std::int64_t column = left; column <= right; ++column) {
                    const std::array<double, 3> w = WeightsAt(uv, (static_cast<double>(column) + 0.5) / size, (static_cast<double>(row) + 0.5) / size);
                    const std::size_t at = static_cast<std::size_t>(row) * size + static_cast<std::size_t>(column);
                    if (!(std::min({w[0], w[1], w[2]}) >= -1e-9) || printed[at] == s + 1) continue;
                    Flat place{};
                    for (std::size_t k = 0; k < 3; ++k) place[0] += w[k] * corners[k][0], place[1] += w[k] * corners[k][1];
                    if (std::abs(place[0]) > wide + texel || std::abs(place[1]) > high + texel) continue;
                    // Four by four looks at a texel, at the picture whose dots are about as far apart as they are.
                    Print print;
                    for (int a = 0; a < 16; ++a) {
                        double x = place[0] + ((a % 4 + 0.5) / 4.0 - 0.5) * texel;
                        const double y = place[1] + ((a / 4 + 0.5) / 4.0 - 0.5) * texel;
                        if (stamp.flip) x = -x;
                        const Print look = alpha.At(x * 10.0 / stamp.size, y * 10.0 / stamp.size, texel * 2.5 / stamp.size, false, false);
                        print.mm += look.mm, print.cover += look.cover;
                    }
                    if (!(print.cover > 0.0)) continue;
                    double fade = 1.0 / 16.0;
                    if (stamp.bend < 180.0) {
                        const double faces = Dot(Unit(Blend(surface.normals[t], w)), foot.normal), ends = Cos(stamp.bend), begins = Cos(std::max(0.0, stamp.bend - kFade));
                        fade *= std::clamp((faces - ends) / (begins - ends), 0.0, 1.0);
                    }
                    printed[at] = static_cast<std::uint32_t>(s + 1);
                    print.cover *= fade, print.mm *= fade * stamp.size * stamp.depth;
                    if (!(print.cover > 0.0)) continue;
                    ++texels;
                    out.texel_mm = std::max(out.texel_mm, texel * 10.0);
                    print = Over({out.mm[at], out.cover[at]}, print, overlap);
                    out.mm[at] = static_cast<float>(print.mm), out.cover[at] = static_cast<float>(print.cover);
                    out.relief[at] = static_cast<float>(print.mm * 10.0 / sides[i]);
                    deep = std::max(deep, std::abs(out.relief[at]));
                }
            }
        }
        out.texels.back() = texels;
        if (texels == 0 && !stamp.may_miss) problem(stamp, "it prints on no texel: its picture is empty, or the UV there has no room on the sheet");
        out.Deep(stamp.name, deep);
    }
    if (!problems.empty()) throw SurfaceError(problems);
    out.Pad(Rasterize(surface, material, size));
    return out;
}

void StampSheet::Deep(const std::string& name, float most) {
    if (most > 1.0001f) too_deep += std::format("{}{}: its relief is {:.3g} times deeper than a height map can hold here; lower its 'depth'", too_deep.empty() ? "" : "\n", name, most);
}

void StampSheet::Pad(const Texels& covered) {
    const std::vector<std::uint32_t> edge = NearestTexels(covered, kPadding);
    for (std::size_t t = 0; t < edge.size(); ++t) {
        if (edge[t] == kNoTexel || edge[t] == t) continue;
        mm[t] = mm[edge[t]], cover[t] = cover[edge[t]], relief[t] = relief[edge[t]];
        if (!chance.empty()) chance[t] = chance[edge[t]];
    }
}

std::string StampSheet::MaskPng(double from, double to, const std::pair<double, double>* chances) const {
    return Grey16(size, [&](std::size_t t) {
        if (!(cover[t] > 0.0f)) return 0.0;
        const double own = chances == nullptr || chance.empty() ? 1.0 : std::clamp((chance[t] - chances->first) / (chances->second - chances->first), 0.0, 1.0);
        return 65535.0 * cover[t] * own * std::clamp((mm[t] / cover[t] - from) / (to - from), 0.0, 1.0);
    });
}

std::string StampSheet::ReliefPng() const {
    if (!too_deep.empty()) throw SurfaceError(too_deep);
    return Grey16(size, [&](std::size_t t) { return 32768.0 + 32767.0 * std::clamp(relief[t], -1.0f, 1.0f); });
}

}  // namespace uzp::surface
