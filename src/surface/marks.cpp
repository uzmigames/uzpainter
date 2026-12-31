#include "surface/marks.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <numbers>
#include <numeric>
#include <tuple>
#include <unordered_map>
#include <utility>

#include "export/png_writer.h"
#include "mesh/mask_image.h"
#include "surface/nearest.h"
#include "surface/sampling.h"

namespace uzp::surface {

namespace {

using Print = MarkPicture::Print;

constexpr double kFarthestCm = 1.0;    ///< from the point of a mark to the mesh
constexpr double kSoftCm = 0.1;        ///< the skin's own relief is what differs from its mean this far around
constexpr double kFacesAway = 0.1;     ///< cosine to the normal at the point: from here on nothing is printed
constexpr double kFacesFully = 0.3;
constexpr double kShadowRough = 0.4;   ///< what a full small shadow takes of the shine
constexpr std::uint32_t kPadding = 16; ///< texels around the islands
constexpr std::uint32_t kBlock = 64;   ///< the images are empty farther than this from a mark
constexpr double kMostSamples = 8.0;   ///< along a side of a texel

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }
double Ramp(double v, double low, double high) { return std::clamp((v - low) / (high - low), 0.0, 1.0); }

// ── CIELAB, D65 ─────────────────────────────────────────────────────────────────────────────────

constexpr double kKnee = 6.0 / 29.0;
double Root(double v) { return v > kKnee * kKnee * kKnee ? std::cbrt(v) : v / (3.0 * kKnee * kKnee) + 4.0 / 29.0; }
double Cube(double v) { return v > kKnee ? v * v * v : (v - 4.0 / 29.0) * 3.0 * kKnee * kKnee; }

std::array<double, 3> LabOf(const std::array<float, 3>& c) {
    const double r = c[0], g = c[1], b = c[2];
    const double x = Root((0.4124564 * r + 0.3575761 * g + 0.1804375 * b) / 0.95047);
    const double y = Root(0.2126729 * r + 0.7151522 * g + 0.0721750 * b);
    const double z = Root((0.0193339 * r + 0.1191920 * g + 0.9503041 * b) / 1.08883);
    return {116.0 * y - 16.0, 500.0 * (x - y), 200.0 * (y - z)};
}

std::array<float, 3> LightOf(const std::array<double, 3>& lab) {
    const double f = (lab[0] + 16.0) / 116.0;
    const double x = Cube(f + lab[1] / 500.0) * 0.95047, y = Cube(f), z = Cube(f - lab[2] / 200.0) * 1.08883;
    const auto held = [](double v) { return static_cast<float>(std::clamp(v, 0.0, 1.0)); };
    return {held(3.2404542 * x - 1.5371385 * y - 0.4985314 * z), held(-0.9692660 * x + 1.8760108 * y + 0.0415560 * z),
            held(0.0556434 * x - 0.2040259 * y + 1.0572252 * z)};
}

// ── The place of a mark ─────────────────────────────────────────────────────────────────────────

/// The triangles of one material and who shares their points.
struct Skin {
    std::vector<std::int32_t> triangles;
    std::vector<Vec3> facing;                      ///< per triangle of the surface
    std::vector<std::vector<std::int32_t>> around; ///< per point, the triangles of the material

    Skin(const Surface& surface, std::int32_t material) : facing(surface.triangles.size()), around(surface.points.size()) {
        for (std::size_t t = 0; t < surface.triangles.size(); ++t) {
            const std::array<Vec3, 3> p = surface.Corners(t);
            const Vec3 across = Cross(p[1] - p[0], p[2] - p[0]);
            if (surface.material[t] != material || !(Length(across) > 0.0)) continue;
            facing[t] = Unit(across);
            // The normals say which side is out: a mirrored part has its corners the other way round.
            if (Dot(facing[t], surface.normals[t][0] + surface.normals[t][1] + surface.normals[t][2]) < 0.0) facing[t] = facing[t] * -1.0;
            triangles.push_back(static_cast<std::int32_t>(t));
            for (const std::int32_t point : surface.triangles[t]) around[U(point)].push_back(static_cast<std::int32_t>(t));
        }
    }
};

struct Placed {
    const Mark* mark = nullptr;
    Vec3 at{}, x{}, y{}, normal{};                 ///< the picture's right and up, and out of the surface
    double wide = 0.0, high = 0.0;                 ///< half the picture, cm
    std::vector<std::int32_t> triangles;
    std::vector<double> sheet_cm;                  ///< per triangle, one side of the sheet on its island

    /// A point in the plane of the mark, as far from its middle as it is in space: this follows a bend.
    [[nodiscard]] std::array<double, 2> Flat(Vec3 point) const {
        const Vec3 d = point - at;
        const double right = Dot(d, x), up = Dot(d, y), flat = std::hypot(right, up);
        const double longer = flat > 0.0 ? Length(d) / flat : 1.0;
        return {right * longer, up * longer};
    }
};

/// One side of the sheet in centimetres, for each triangle: one number for all of an island that the mark touches,
/// or the relief would show its triangles.
std::vector<double> SheetSides(const Surface& surface, const std::vector<std::int32_t>& triangles) {
    std::vector<std::size_t> root(triangles.size());
    std::iota(root.begin(), root.end(), std::size_t{0});
    const auto top = [&](std::size_t i) {
        while (root[i] != i) i = root[i] = root[root[i]];
        return i;
    };
    std::map<std::tuple<std::int32_t, float, float>, std::size_t> corners;
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        const std::size_t t = U(triangles[i]);
        for (std::size_t k = 0; k < 3; ++k) {
            const auto [same, added] = corners.try_emplace({surface.triangles[t][k], surface.uv[t][k].u, surface.uv[t][k].v}, i);
            if (!added) root[top(i)] = top(same->second);
        }
    }
    std::vector<Area> area(triangles.size());
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        const std::size_t t = U(triangles[i]);
        const std::array<Vec3, 3> p = surface.Corners(t);
        const auto& uv = surface.uv[t];
        area[top(i)].space += 0.5 * Length(Cross(p[1] - p[0], p[2] - p[0]));
        area[top(i)].sheet += 0.5 * std::abs((double{uv[1].u} - uv[0].u) * (double{uv[2].v} - uv[0].v) - (double{uv[1].v} - uv[0].v) * (double{uv[2].u} - uv[0].u));
    }
    std::vector<double> out(triangles.size());
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        const Area& whole = area[top(i)];
        out[i] = whole.sheet > 0.0 ? std::sqrt(whole.space / whole.sheet) : 0.0;
    }
    return out;
}

Placed Place(const Surface& surface, const Skin& skin, const NearestPoint& nearest, const Mark& mark) {
    const NearestPoint::Hit hit = nearest.Find(mark.at, 1e9);
    if (hit.triangle < 0) throw SurfaceError("the mesh has no surface to lay it on");
    if (hit.distance > kFarthestCm) {
        throw SurfaceError(std::format("'at' is {:.1f} mm from the mesh, and it may be {:.0f} mm at most", hit.distance * 10.0, kFarthestCm * 10.0));
    }
    const std::size_t under = U(skin.triangles[U(hit.triangle)]);
    Placed out;
    out.mark = &mark;
    out.at = Blend(surface.Corners(under), hit.weights);
    out.normal = Unit(Blend(surface.normals[under], hit.weights));
    if (!(Length(out.normal) > 0.0)) out.normal = skin.facing[under];
    const Vec3 up = Unit(mark.up), flat = up - out.normal * Dot(up, out.normal);
    if (!(Length(flat) > 0.05)) throw SurfaceError("'up' points along the normal of the surface there: give another direction for the top of the picture");
    const Vec3 y = Unit(flat), x = Cross(y, out.normal);
    const double turn = mark.turn * std::numbers::pi / 180.0;
    out.x = x * std::cos(turn) + y * std::sin(turn);
    out.y = y * std::cos(turn) - x * std::sin(turn);
    out.wide = mark.size_mm / 20.0;
    out.high = out.wide * mark.picture.height / mark.picture.width;

    // Only what hangs together with the point, faces the same way and is near its plane: not the other side of an ear,
    // nor the other lip.
    const double around = std::hypot(out.wide, out.high) + kSoftCm, reach = mark.reach_mm / 10.0;
    const auto touched = [&](std::size_t t) {
        if (!(Dot(skin.facing[t], out.normal) > kFacesAway)) return false;
        std::array<double, 3> low, high;
        low.fill(1e30), high.fill(-1e30);
        for (const Vec3& p : surface.Corners(t)) {
            const Vec3 d = p - out.at;
            const std::array<double, 3> in{Dot(d, out.x), Dot(d, out.y), Dot(d, out.normal)};
            for (std::size_t a = 0; a < 3; ++a) low[a] = std::min(low[a], in[a]), high[a] = std::max(high[a], in[a]);
        }
        return low[0] <= around && high[0] >= -around && low[1] <= around && high[1] >= -around && low[2] <= reach && high[2] >= -reach;
    };
    std::vector<bool> seen(surface.triangles.size());
    out.triangles.push_back(static_cast<std::int32_t>(under));
    seen[under] = true;
    for (std::size_t next = 0; next < out.triangles.size(); ++next) {
        for (const std::int32_t point : surface.triangles[U(out.triangles[next])]) {
            for (const std::int32_t t : skin.around[U(point)]) {
                if (seen[U(t)]) continue;
                seen[U(t)] = true;
                if (touched(U(t))) out.triangles.push_back(t);
            }
        }
    }
    out.sheet_cm = SheetSides(surface, out.triangles);
    return out;
}

// ── Printing ────────────────────────────────────────────────────────────────────────────────────

/// A texel under a mark.
struct Spot {
    std::uint32_t texel = 0;
    Vec3 point{};
    double sheet_cm = 0.0;
    Print print{};
};

/// The picture at a point of its plane between its four nearest texels; nothing beyond it.
void Add(Print& sum, const Placed& placed, double right, double up) {
    const MarkPicture& picture = placed.mark->picture;
    if (placed.mark->flip) right = -right;
    const double column = (right / placed.wide + 1.0) * 0.5 * picture.width - 0.5, row = (1.0 - up / placed.high) * 0.5 * picture.height - 0.5;
    const double left = std::floor(column), top = std::floor(row);
    for (int corner = 0; corner < 4; ++corner) {
        const double c = left + (corner & 1), r = top + (corner >> 1);
        if (!(c >= 0.0 && r >= 0.0 && c < picture.width && r < picture.height)) continue;
        const auto weight = static_cast<float>((1.0 - std::abs(column - c)) * (1.0 - std::abs(row - r)));
        const Print& print = picture.prints[static_cast<std::size_t>(r) * picture.width + static_cast<std::size_t>(c)];
        for (std::size_t p = 0; p < sum.size(); ++p) sum[p] += weight * print[p];
    }
}

/// The texels the mark covers, and the ones a little around it, with what it prints on them.
std::vector<Spot> Spots(const Surface& surface, const Placed& placed, std::uint32_t size, std::vector<bool>& taken) {
    std::vector<Spot> out;
    const Mark& mark = *placed.mark;
    const double reach = mark.reach_mm / 10.0;
    for (std::size_t i = 0; i < placed.triangles.size(); ++i) {
        if (!(placed.sheet_cm[i] > 0.0)) continue;
        const std::size_t t = U(placed.triangles[i]);
        const std::array<Vec3, 3> corners = surface.Corners(t);
        const auto& uv = surface.uv[t];
        const auto range = [&](double a, double b, double c) {
            return std::pair{static_cast<std::int64_t>(std::clamp(std::ceil(std::min({a, b, c}) * size - 0.5), 0.0, static_cast<double>(size))),
                             static_cast<std::int64_t>(std::clamp(std::floor(std::max({a, b, c}) * size - 0.5), -1.0, size - 1.0))};
        };
        const auto [left, right] = range(uv[0].u, uv[1].u, uv[2].u);
        const auto [top, bottom] = range(1.0 - uv[0].v, 1.0 - uv[1].v, 1.0 - uv[2].v);
        const double texel_cm = placed.sheet_cm[i] / size;
        const double fine = std::clamp(std::ceil(texel_cm * mark.picture.width / (2.0 * placed.wide) - 0.1), 1.0, kMostSamples);
        for (std::int64_t row = top; row <= bottom; ++row) {
            for (std::int64_t column = left; column <= right; ++column) {
                const auto texel = static_cast<std::uint32_t>(row * size + column);
                const std::array<double, 3> w = WeightsAt(uv, (static_cast<double>(column) + 0.5) / size, (static_cast<double>(row) + 0.5) / size);
                if (!(std::min({w[0], w[1], w[2]}) >= -1e-9) || taken[texel]) continue;
                Spot spot{texel, Blend(corners, w), placed.sheet_cm[i], {}};
                const std::array<double, 2> flat = placed.Flat(spot.point);
                if (std::abs(flat[0]) > placed.wide + kSoftCm || std::abs(flat[1]) > placed.high + kSoftCm) continue;
                taken[texel] = true;
                for (double a = 0.5; a < fine; ++a) {
                    for (double b = 0.5; b < fine; ++b) Add(spot.print, placed, flat[0] + (a / fine - 0.5) * texel_cm, flat[1] + (b / fine - 0.5) * texel_cm);
                }
                const double away = std::abs(Dot(spot.point - placed.at, placed.normal));
                const double fade = Ramp(Dot(Unit(Blend(surface.normals[t], w)), placed.normal), kFacesAway, kFacesFully) * (1.0 - Ramp(away, 0.75 * reach, reach));
                for (std::size_t p = 0; p < MarkPicture::kParts; ++p) {
                    spot.print[p] *= static_cast<float>(fade / (fine * fine) * (p == MarkPicture::kRelief ? mark.depth : mark.strength));
                }
                out.push_back(spot);
            }
        }
    }
    for (const Spot& spot : out) taken[spot.texel] = false;
    return out;
}

/// The mean height around each spot that is smoothed, in space, so that a cut of the UV does not show in it.
std::vector<double> SoftHeights(const std::vector<Spot>& spots, const std::vector<float>& height) {
    std::vector<double> out(spots.size());
    if (std::ranges::none_of(spots, [](const Spot& s) { return s.print[MarkPicture::kSmooth] > 0.0f; })) return out;
    const auto cell = [](double v) { return static_cast<std::int64_t>(std::floor(v / kSoftCm)); };
    const auto key = [](std::int64_t x, std::int64_t y, std::int64_t z) { return (x & 0x1fffff) << 42 | (y & 0x1fffff) << 21 | (z & 0x1fffff); };
    std::unordered_map<std::int64_t, std::vector<std::uint32_t>> cells;
    for (std::size_t i = 0; i < spots.size(); ++i) {
        const Vec3& p = spots[i].point;
        cells[key(cell(p.x), cell(p.y), cell(p.z))].push_back(static_cast<std::uint32_t>(i));
    }
    ForRanges(spots.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t i = first; i < last; ++i) {
            if (!(spots[i].print[MarkPicture::kSmooth] > 0.0f)) continue;
            const Vec3& p = spots[i].point;
            double sum = 0.0, weights = 0.0;
            for (std::int64_t n = 0; n < 27; ++n) {
                const auto found = cells.find(key(cell(p.x) + n % 3 - 1, cell(p.y) + n / 3 % 3 - 1, cell(p.z) + n / 9 - 1));
                if (found == cells.end()) continue;
                for (const std::uint32_t other : found->second) {
                    const Vec3 d = spots[other].point - p;
                    const double weight = std::max(0.0, 1.0 - Dot(d, d) / (kSoftCm * kSoftCm)) * spots[other].sheet_cm * spots[other].sheet_cm;
                    sum += weight * height[spots[other].texel];
                    weights += weight;
                }
            }
            out[i] = sum / weights;  // the spot itself weighs something
        }
    });
    return out;
}

std::uint16_t Code16(double v) { return static_cast<std::uint16_t>(std::lround(std::clamp(v, 0.0, 1.0) * 65535.0)); }

mesh::ImageRgba16 Decoded(const std::string& bytes, const char* what, MarkPicture& out) {
    mesh::ImageRgba16 image = mesh::DecodePng(bytes);
    if (out.prints.empty()) {
        out.width = image.width, out.height = image.height;
        out.prints.resize(std::size_t{image.width} * image.height);
    } else if (image.width != out.width || image.height != out.height) {
        throw SurfaceError(std::format("its {} picture is {} x {}, and another one of the mark is {} x {}", what, image.width, image.height, out.width, out.height));
    }
    return image;
}

}  // namespace

MarkPicture ReadMark(const std::optional<std::string>& colour, const std::optional<std::string>& skin, const std::optional<std::string>& relief) {
    MarkPicture out;
    if (!colour && (skin || !relief)) throw SurfaceError(skin ? "it has a skin picture and no colour picture, which holds the amount" : "it has no picture");
    if (colour) {
        const mesh::ImageRgba16 image = Decoded(*colour, "colour", out);
        for (std::size_t i = 0; i < out.prints.size(); ++i) {
            const std::uint16_t* const code = &image.rgba[4 * i];
            const float amount = static_cast<float>(code[3]) / 65535.0f;
            out.prints[i][MarkPicture::kAmount] = amount;
            for (std::size_t c = 0; c < 3; ++c) out.prints[i][MarkPicture::kLight + c] = amount * (static_cast<float>(code[c]) / 257.0f - 128.0f) / 2.0f;
        }
    }
    if (skin) {
        const mesh::ImageRgba16 image = Decoded(*skin, "skin", out);
        for (std::size_t i = 0; i < out.prints.size(); ++i) {
            const std::uint16_t* const code = &image.rgba[4 * i];
            out.prints[i][MarkPicture::kShine] = out.prints[i][MarkPicture::kAmount] * (static_cast<float>(code[0]) / 257.0f - 128.0f) / 255.0f;
            out.prints[i][MarkPicture::kSmooth] = 1.0f - static_cast<float>(code[1]) / 65535.0f;
            out.prints[i][MarkPicture::kCavity] = static_cast<float>(code[2]) / 65535.0f;
        }
    }
    if (relief) {
        const mesh::ImageRgba16 image = Decoded(*relief, "relief", out);
        if (image.bit_depth != 16) throw SurfaceError("its relief picture must have 16 bits");
        for (std::size_t i = 0; i < out.prints.size(); ++i) out.prints[i][MarkPicture::kRelief] = (static_cast<float>(image.rgba[4 * i]) - 32768.0f) / 1000.0f;
    }
    return out;
}

Mark Mirrored(Mark mark) {
    mark.at.x = -mark.at.x;
    mark.up.x = -mark.up.x;
    mark.turn = -mark.turn;
    mark.flip = !mark.flip;
    mark.name += " (the other side)";
    return mark;
}

MarksLayer LayMarks(const Surface& surface, std::int32_t material, const std::vector<Mark>& marks, MarkedPaint paint) {
    const std::uint32_t size = paint.size;
    const Skin skin(surface, material);
    std::vector<std::array<Vec3, 3>> corners;
    for (const std::int32_t t : skin.triangles) corners.push_back(surface.Corners(U(t)));
    const NearestPoint nearest(std::move(corners));

    std::string problems;
    const auto problem = [&](const Mark& mark, const std::string& what) { problems += (problems.empty() ? "" : "\n") + mark.name + ": " + what; };
    std::vector<Placed> placed;
    for (const Mark& mark : marks) {
        try {
            placed.push_back(Place(surface, skin, nearest, mark));
        } catch (const SurfaceError& error) {
            problem(mark, error.what());
        }
    }
    if (!problems.empty()) throw SurfaceError(problems);

    MarksLayer out;
    const std::vector<float> before = paint.height;
    std::vector<bool> taken(std::size_t{size} * size);
    std::vector<std::uint8_t> changed(taken.size());
    for (const Placed& each : placed) {
        const std::vector<Spot> spots = Spots(surface, each, size, taken);
        const std::vector<double> soft = SoftHeights(spots, paint.height);
        std::size_t printed = 0;
        for (std::size_t i = 0; i < spots.size(); ++i) {
            const Print& print = spots[i].print;
            const std::uint32_t texel = spots[i].texel;
            if (std::ranges::all_of(print, [](float v) { return std::abs(v) < 1e-4f; })) continue;
            ++printed;
            changed[texel] = 1;
            if (print[MarkPicture::kAmount] > 0.0f) {
                std::array<double, 3> lab = LabOf(paint.colour[texel]);
                for (std::size_t c = 0; c < 3; ++c) lab[c] += print[MarkPicture::kLight + c];
                paint.colour[texel] = LightOf(lab);
            }
            float& rough = paint.rough[texel];
            rough = std::clamp(rough + print[MarkPicture::kShine], 0.0f, 1.0f);
            rough += print[MarkPicture::kCavity] * static_cast<float>(kShadowRough) * (1.0f - rough);
            float& height = paint.height[texel];
            const double smooth = print[MarkPicture::kSmooth];
            height = static_cast<float>(height + (smooth > 0.0 ? (soft[i] - height) * smooth : 0.0) + print[MarkPicture::kRelief] * 10.0 / spots[i].sheet_cm);
            if (std::abs(height - before[texel]) >= 1.0f && !problems.ends_with("this mesh")) {
                problem(*each.mark, "its relief is deeper than a height map can hold on this mesh");
            }
        }
        if (printed == 0) problem(*each.mark, "it prints on no texel: its picture is empty, or the UV there has no room on the sheet");
        out.texels.push_back(printed);
    }
    if (!problems.empty()) throw SurfaceError(problems);

    // The texels around an island show what is at its edge.
    const std::vector<std::uint32_t> edge = NearestTexels(Rasterize(surface, material, size), kPadding);
    const std::uint32_t blocks = (size + kBlock - 1) / kBlock;
    std::vector<std::uint8_t> near(std::size_t{blocks} * blocks);
    const auto from = [&](std::size_t texel) { return edge[texel] == kNoTexel || changed[edge[texel]] == 0 ? texel : std::size_t{edge[texel]}; };
    for (std::size_t texel = 0; texel < changed.size(); ++texel) {
        if (changed[from(texel)] == 0) continue;
        const std::size_t row = texel / size / kBlock, column = texel % size / kBlock;
        for (std::size_t r = row - (row > 0); r <= std::min<std::size_t>(row + 1, blocks - 1); ++r) {
            for (std::size_t c = column - (column > 0); c <= std::min<std::size_t>(column + 1, blocks - 1); ++c) near[r * blocks + c] = 1;
        }
    }
    exporter::PngImage colour{size, size, 3, 16, std::vector<std::uint16_t>(changed.size() * 3)}, rough{size, size, 1, 16, std::vector<std::uint16_t>(changed.size())};
    exporter::PngImage height{size, size, 1, 16, std::vector<std::uint16_t>(changed.size(), 32768)}, mask{size, size, 1, 8, std::vector<std::uint16_t>(changed.size())};
    ForRanges(changed.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t texel = first; texel < last; ++texel) {
            if (near[texel / size / kBlock * blocks + texel % size / kBlock] == 0) continue;
            const std::size_t shown = from(texel);
            for (std::size_t c = 0; c < 3; ++c) colour.samples[texel * 3 + c] = Code16(FromLight(paint.colour[shown][c]));
            rough.samples[texel] = Code16(paint.rough[shown]);
            if (changed[shown] == 0) continue;
            height.samples[texel] = static_cast<std::uint16_t>(std::lround(32768.0 + (paint.height[shown] - before[shown]) * 32767.0));
            mask.samples[texel] = 255;
        }
    });
    out.colour = exporter::EncodePngInBlocks(colour);
    out.rough = exporter::EncodePngInBlocks(rough);
    out.height = exporter::EncodePngInBlocks(height);
    out.mask = exporter::EncodePngInBlocks(mask);
    return out;
}

}  // namespace uzp::surface
