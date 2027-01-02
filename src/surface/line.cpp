#include "surface/line.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <numbers>
#include <unordered_set>
#include <utility>

#include "surface/placing.h"

namespace uzp::surface {

namespace {

constexpr double kFade = 10.0;             ///< degrees over which a print ends before `bend`, as a stamp
constexpr double kLeastStepCm = 0.01;      ///< between two places of the line
constexpr std::size_t kMostSteps = 20000;  ///< between two points
constexpr int kBridges = 200;              ///< how often the way over a fold is halved: a narrow one takes many
constexpr double kSharpest = 4.0;          ///< how far the tip of a corner may be from the line, in halves of its width

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }
double Cos(double degrees) { return std::cos(degrees * std::numbers::pi / 180.0); }

/// The line from one sharp corner or end to the next, on the surface.
struct Run {
    std::vector<Vec3> at, normal;
    std::vector<double> along, width;  ///< centimetres from its start; times the size
    bool closed = false;
    /// At a corner: the plane between it and the run on the other side, pointing along the line.
    std::optional<Vec3> first, last;
    double tip = 1.0;  ///< how far the sharper of its corners reaches, in halves of the width

    [[nodiscard]] double Length() const { return along.back(); }
};

struct OnSurface {
    Vec3 at{}, normal{};
    std::size_t triangle = 0;
};

/// Brings places to the surface.
struct Ground {
    const Surface& surface;
    const Skin& skin;
    const NearestPoint& nearest;

    /// The nearest place within `within`, where the surface does not face away from `normal` when it is given.
    [[nodiscard]] std::optional<OnSurface> Find(Vec3 from, double within, const Vec3* normal) const {
        const auto same_side = [&](std::int32_t i) { return Dot(skin.facing[U(skin.triangles[U(i)])], *normal) > 0.0; };
        const NearestPoint::Hit hit = normal == nullptr ? nearest.Find(from, within) : nearest.Find(from, within, same_side);
        if (hit.triangle < 0) return std::nullopt;
        OnSurface out;
        out.triangle = U(skin.triangles[U(hit.triangle)]);
        out.at = Blend(surface.Corners(out.triangle), hit.weights);
        out.normal = Unit(Blend(surface.normals[out.triangle], hit.weights));
        if (!(uv::Length(out.normal) > 0.0)) out.normal = skin.facing[out.triangle];
        return out;
    }
};

/// Between `b` and `c` at 0 to 1, on the centripetal Catmull-Rom curve through the four.
Vec3 Curve(Vec3 a, Vec3 b, Vec3 c, Vec3 d, double s) {
    const double t1 = std::sqrt(uv::Length(b - a)), t2 = t1 + std::sqrt(uv::Length(c - b)), t3 = t2 + std::sqrt(uv::Length(d - c));
    const double t = t1 + s * (t2 - t1);
    const auto mix = [&](Vec3 p, Vec3 q, double from, double to) { return p * ((to - t) / (to - from)) + q * ((t - from) / (to - from)); };
    const Vec3 ab = mix(a, b, 0.0, t1), bc = mix(b, c, t1, t2), cd = mix(c, d, t2, t3);
    return mix(mix(ab, bc, 0.0, t2), mix(bc, cd, t1, t3), t1, t2);
}

/// The surface between two places of it that are farther apart than `step`, as down one side of a fold and up the
/// other: each half again until the steps are small. False when there is a gap.
bool Bridge(const Ground& ground, const OnSurface& from, const OnSurface& to, double step, int left, std::vector<OnSurface>& out) {
    const double apart = uv::Length(to.at - from.at);
    if (apart <= step) return true;
    const Vec3 facing = Unit(from.normal + to.normal);
    const std::optional<OnSurface> middle = left == 0 ? std::nullopt : ground.Find((from.at + to.at) * 0.5, apart, &facing);
    if (!middle || !Bridge(ground, from, *middle, step, left - 1, out)) return false;
    out.push_back(*middle);
    return Bridge(ground, *middle, to, step, left - 1, out);
}

/// Takes the kinks out of `places` that are short beside `smooth`: each goes towards the middle of its neighbours and
/// back to the surface, and its normal with it. The ends of an open line stay.
void Smooth(const Ground& ground, std::vector<OnSurface>& places, bool closed, double smooth) {
    if (places.size() < 3) return;
    double length = 0.0;
    for (std::size_t i = 1; i < places.size(); ++i) length += uv::Length(places[i].at - places[i - 1].at);
    const double step = length / static_cast<double>(places.size() - 1);
    const int rounds = static_cast<int>(std::clamp(2.0 * smooth * smooth / (step * step), 1.0, 200.0));
    const std::size_t count = closed ? places.size() - 1 : places.size();  // the last of a closed one is the first again
    for (int round = 0; round < rounds; ++round) {
        std::vector<OnSurface> next = places;
        ForRanges(count, [&](std::size_t first, std::size_t last) {
            for (std::size_t i = first; i < last; ++i) {
                if (!closed && (i == 0 || i + 1 == count)) continue;
                const OnSurface &a = places[(i + count - 1) % count], &b = places[i], &c = places[(i + 1) % count];
                const Vec3 normal = Unit(b.normal * 2.0 + a.normal + c.normal);
                const std::optional<OnSurface> found = ground.Find(b.at * 0.5 + (a.at + c.at) * 0.25, 1e9, &normal);
                if (found) next[i] = {found->at, normal, found->triangle};
            }
        });
        if (closed) next.back() = next.front();
        places = std::move(next);
    }
}

/// Makes runs of a way; `triangles` gets those that the line goes over.
std::vector<Run> RunsOf(const Ground& ground, const Line& line, const Line::Way& way, double half, std::unordered_set<std::int32_t>& triangles) {
    const double step = std::max(kLeastStepCm, half / 8.0);
    std::vector<OnSurface> points;
    std::vector<double> widths;
    for (std::size_t i = 0; i < way.points.size(); ++i) {
        const std::optional<OnSurface> found = ground.Find(way.points[i], 1e9, nullptr);
        if (!found) throw SurfaceError("the mesh has no surface to lay it on");
        const double away = uv::Length(found->at - way.points[i]) * 10.0;
        if (away > line.reach_mm) throw SurfaceError(std::format("point {} is {:.1f} mm from the mesh, and it may be {:g} mm at most ('reach_mm')", i, away, line.reach_mm));
        if (!points.empty() && uv::Length(found->at - points.back().at) < 1e-6) continue;  // twice the same
        points.push_back(*found);
        widths.push_back(way.widths.empty() ? 1.0 : way.widths[i]);
    }
    if (way.closed && points.size() > 1 && uv::Length(points.front().at - points.back().at) < 1e-6) points.pop_back(), widths.pop_back();
    const std::size_t count = points.size();
    if (count < (way.closed ? 3u : 2u)) throw SurfaceError(way.closed ? "a closed line needs three different points" : "a line needs two different points");

    const auto turns = [&](std::size_t i) {
        const Vec3 in = Unit(points[i].at - points[(i + count - 1) % count].at), out = Unit(points[(i + 1) % count].at - points[i].at);
        return Dot(in, out) < Cos(line.corner);
    };
    std::vector<std::size_t> cuts;  // the corners
    for (std::size_t i = way.closed ? 0 : 1; i < (way.closed ? count : count - 1); ++i) {
        if (turns(i)) cuts.push_back(i);
    }
    // The points of each run, one after the other; a closed line without a corner begins and ends at its first.
    std::vector<std::vector<std::size_t>> parts;
    const auto part = [&](std::size_t from, std::size_t to) {
        std::vector<std::size_t>& out = parts.emplace_back();
        for (std::size_t i = from; i <= to; ++i) out.push_back(i % count);
    };
    if (way.closed) {
        if (cuts.empty()) part(0, count);
        for (std::size_t c = 0; c < cuts.size(); ++c) part(cuts[c], c + 1 < cuts.size() ? cuts[c + 1] : cuts[0] + count);
    } else {
        std::size_t from = 0;
        for (const std::size_t cut : cuts) part(from, cut), from = cut;
        part(from, count - 1);
    }

    std::vector<Run> runs;
    for (const std::vector<std::size_t>& part_points : parts) {
        Run& run = runs.emplace_back();
        run.closed = way.closed && cuts.empty();
        std::vector<OnSurface> places;
        std::vector<double> wide;
        const std::size_t last = part_points.size() - 1;
        places.push_back(points[part_points[0]]), wide.push_back(widths[part_points[0]]);
        for (std::size_t i = 0; i < last; ++i) {
            const OnSurface &b = points[part_points[i]], &c = points[part_points[i + 1]];
            // Before the first and after the last the curve goes straight on.
            const Vec3 a = i > 0 ? points[part_points[i - 1]].at : run.closed ? points[part_points[last - 1]].at : b.at * 2.0 - c.at;
            const Vec3 d = i + 1 < last ? points[part_points[i + 2]].at : run.closed ? points[part_points[1]].at : c.at * 2.0 - b.at;
            const double chord = uv::Length(c.at - b.at);
            const std::size_t steps = std::clamp<std::size_t>(static_cast<std::size_t>(std::ceil(chord / step)), 1, kMostSteps);
            OnSurface before = b;
            for (std::size_t s = 1; s <= steps; ++s) {
                const double part_way = static_cast<double>(s) / static_cast<double>(steps);
                const Vec3 free = Curve(a, b.at, c.at, d, part_way);
                // As the two points face, or it would go round the hem of a cloth to the lining.
                const Vec3 facing = b.normal * (1.0 - part_way) + c.normal * part_way;
                const std::optional<OnSurface> found =
                    s == steps ? std::optional(c) : ground.Find(free, line.reach_mm / 10.0 + chord, uv::Length(facing) > 0.1 ? &facing : &before.normal);
                std::vector<OnSurface> between;
                if (!found || !Bridge(ground, before, *found, 3.0 * step, kBridges, between)) {
                    const Vec3 edge = between.empty() ? before.at : between.back().at;
                    throw SurfaceError(std::format("between the points {} and {} the line leaves the surface at [{:.3f}, {:.3f}, {:.3f}]: give it points on the way", part_points[i], part_points[i + 1],
                                                   edge.x / 100.0, edge.y / 100.0, edge.z / 100.0));
                }
                before = *found;
                between.push_back(before);
                places.insert(places.end(), between.begin(), between.end());
                wide.resize(places.size(), widths[part_points[i]] + part_way * (widths[part_points[i + 1]] - widths[part_points[i]]));
            }
        }
        Smooth(ground, places, run.closed, half / 2.0);
        for (std::size_t i = 0; i < places.size(); ++i) {
            triangles.insert(static_cast<std::int32_t>(places[i].triangle));
            const double gone = run.at.empty() ? 0.0 : uv::Length(places[i].at - run.at.back());
            if (!run.at.empty() && gone < 1e-7) continue;
            run.along.push_back(run.at.empty() ? 0.0 : run.along.back() + gone);
            run.at.push_back(places[i].at), run.normal.push_back(places[i].normal), run.width.push_back(wide[i]);
        }
    }
    const auto leaves = [](const Run& run) { return Unit(run.at[1] - run.at[0]); };
    const auto arrives = [](const Run& run) { return Unit(run.at.back() - run.at[run.at.size() - 2]); };
    for (std::size_t r = 0; r < runs.size(); ++r) {
        const bool joins = r + 1 < runs.size() || (way.closed && !cuts.empty());
        if (!joins) continue;
        Run& next = runs[(r + 1) % runs.size()];
        const Vec3 both = arrives(runs[r]) + leaves(next);
        // Straight back: there is no plane between them, and each ends where it is.
        if (!(uv::Length(both) > 1e-3)) continue;
        runs[r].last = next.first = Unit(both);
        const double tip = std::min(kSharpest, 2.0 / uv::Length(both));
        runs[r].tip = std::max(runs[r].tip, tip), next.tip = std::max(next.tip, tip);
    }
    return runs;
}

/// A place beside the line.
struct Beside {
    double x = 0.0, along = 0.0;  ///< centimetres: to the right of the line, and from its start
    Vec3 normal{};                ///< of the surface at the line
};

/// Every time that `run` passes within `within` of `point`, in the order of the line.
void Passes(const Run& run, const NearestPoint& segments, Vec3 point, Vec3 normal, double within, std::vector<std::int32_t>& found, std::vector<Beside>& out) {
    found.clear(), out.clear();
    segments.Near(point, within, [&](std::int32_t i) { found.push_back(i); });
    std::sort(found.begin(), found.end());
    struct Foot {
        std::int32_t segment = -1;
        double distance = 0.0, part = 0.0;
    };
    std::vector<std::pair<Foot, std::pair<std::int32_t, std::int32_t>>> groups;  // the nearest of neighbours, and which they are
    for (const std::int32_t i : found) {
        const Vec3 a = run.at[U(i)], way = run.at[U(i) + 1] - a;
        const double part = std::clamp(Dot(point - a, way) / Dot(way, way), 0.0, 1.0);
        const double distance = uv::Length(point - (a + way * part));
        if (distance > within) continue;
        if (groups.empty() || groups.back().second.second + 1 != i) groups.push_back({{i, distance, part}, {i, i}});
        else if (distance < groups.back().first.distance) groups.back().first = {i, distance, part};
        groups.back().second.second = i;
    }
    if (run.closed && groups.size() > 1 && groups.front().second.first == 0 && U(groups.back().second.second) + 2 == run.at.size()) {
        if (groups.back().first.distance < groups.front().first.distance) groups.front().first = groups.back().first;
        groups.pop_back();
    }
    for (const auto& [foot, range] : groups) {
        const std::size_t i = U(foot.segment);
        const Vec3 a = run.at[i], b = run.at[i + 1], tangent = Unit(b - a), at = a + (b - a) * foot.part;
        Beside beside;
        beside.normal = Unit(run.normal[i] * (1.0 - foot.part) + run.normal[i + 1] * foot.part);
        beside.along = run.along[i] + foot.part * (run.along[i + 1] - run.along[i]);
        Vec3 away = point - at;
        // Beyond an end the line goes straight on, up to the plane of the corner.
        const bool before = !run.closed && i == 0 && foot.part <= 0.0, after = !run.closed && i + 2 == run.at.size() && foot.part >= 1.0;
        if (before || after) {
            const double over = Dot(away, tangent);
            beside.along += over, away = away - tangent * over;
        }
        const double near_corner = 3.0 * within;
        if (run.last && beside.along > run.Length() - near_corner && Dot(point - run.at.back(), *run.last) > 0.0) continue;
        if (run.first && beside.along < near_corner && Dot(point - run.at.front(), *run.first) <= 0.0) continue;
        // Over a round surface the way is longer than the straight one, by how far it turns.
        const double turned = std::acos(std::clamp(Dot(normal, beside.normal), -1.0, 1.0)) / 2.0;
        beside.x = uv::Length(away) * (turned > 1e-3 ? turned / std::sin(turned) : 1.0);
        if (Dot(away, Cross(tangent, beside.normal)) < 0.0) beside.x = -beside.x;
        out.push_back(beside);
    }
}

double WidthAt(const Run& run, double along) {
    const auto after = std::upper_bound(run.along.begin(), run.along.end(), along);
    if (after == run.along.begin()) return run.width.front();
    if (after == run.along.end()) return run.width.back();
    const auto i = static_cast<std::size_t>(after - run.along.begin());
    const double part = (along - run.along[i - 1]) / (run.along[i] - run.along[i - 1]);
    return run.width[i - 1] + part * (run.width[i] - run.width[i - 1]);
}

}  // namespace

Line::Way Mirrored(Line::Way way) {
    for (Vec3& point : way.points) point.x = -point.x;
    way.flip = !way.flip;
    return way;
}

Alpha ProfileOf(ProfileShape shape, double width_mm, double height_mm, double edge_mm) {
    constexpr std::uint32_t kAcross = 256;
    Alpha out;
    out.width_mm = width_mm, out.length_mm = width_mm;
    for (std::uint32_t across = kAcross; across >= 2; across /= 2) {
        Alpha::Level& level = out.levels.emplace_back(Alpha::Level{across, 1, std::vector<float>(across), std::vector<float>(across, 1.0f)});
        constexpr int kLooks = 16;
        for (std::uint32_t c = 0; c < across; ++c) {
            double sum = 0.0;
            for (int look = 0; look < kLooks; ++look) {
                const double x = std::abs(2.0 * (c + (look + 0.5) / kLooks) / across - 1.0);  // 0 in the middle, 1 at the sides
                switch (shape) {
                    case ProfileShape::round: sum += std::sqrt(1.0 - x * x); break;
                    case ProfileShape::smooth: sum += 0.5 + 0.5 * std::cos(std::numbers::pi * x); break;
                    case ProfileShape::flat: sum += edge_mm > 0.0 ? std::min(1.0, (1.0 - x) * width_mm / 2.0 / edge_mm) : 1.0; break;
                    case ProfileShape::sharp: sum += 1.0 - x; break;
                }
            }
            level.mm[c] = static_cast<float>(height_mm * sum / kLooks);
        }
    }
    return out;
}

LineSheet LayLine(const Surface& surface, std::int32_t material, const Line& line, std::uint32_t size) {
    const Skin skin(surface, material);
    const NearestPoint nearest = skin.Nearest(surface);
    const Ground ground{surface, skin, nearest};
    const Alpha& alpha = *line.alpha;
    LineSheet out;
    StampSheet& sheet = out.sheet;
    sheet.size = size;
    sheet.mm.resize(std::size_t{size} * size), sheet.cover.resize(sheet.mm.size()), sheet.relief.resize(sheet.mm.size());
    std::string problems;
    std::vector<std::uint32_t> printed(sheet.mm.size());  // by which run last, from 1
    std::uint32_t run_number = 0;
    for (std::size_t w = 0; w < line.ways.size(); ++w) {
        const Line::Way& way = line.ways[w];
        const std::string name = line.ways.size() > 1 ? std::format("{}, line {}", line.name, w) : line.name;
        sheet.texels.push_back(0);
        const double widest = way.widths.empty() ? 1.0 : *std::max_element(way.widths.begin(), way.widths.end());
        const double half = alpha.width_mm * line.size * widest / 20.0;
        std::unordered_set<std::int32_t> own;  // the triangles under the line
        std::vector<Run> runs;
        try {
            runs = RunsOf(ground, line, way, half, own);
        } catch (const SurfaceError& error) {
            problems += (problems.empty() ? "" : "\n") + name + ": " + error.what();
            continue;
        }
        // What lies near it and hangs together with it: not the next sheet of cloth, a finger's width above.
        std::unordered_set<std::int32_t> near;
        for (const Run& run : runs) {
            for (const Vec3& at : run.at) {
                nearest.Near(at, (1.0 + run.tip) * half, [&](std::int32_t i) { near.insert(skin.triangles[U(i)]); });
            }
        }
        std::vector<std::int32_t> triangles(own.begin(), own.end());
        for (std::size_t i = 0; i < triangles.size(); ++i) {
            for (const std::int32_t point : surface.triangles[U(triangles[i])]) {
                for (const std::int32_t other : skin.around[U(point)]) {
                    if (near.contains(other) && own.insert(other).second) triangles.push_back(other);
                }
            }
        }
        std::sort(triangles.begin(), triangles.end());
        const std::vector<double> sides = SheetSides(surface, triangles);

        float deep = 0.0f;
        std::vector<std::int32_t> found;
        std::vector<Beside> passes;
        for (const Run& run : runs) {
            ++run_number;
            out.length_cm += run.Length();
            const double length_mm = run.Length() * 10.0, wanted = line.step_mm.value_or(alpha.length_mm * line.size);
            const double count = std::max(1.0, std::round(length_mm / wanted)), period = length_mm / count;
            out.placed += static_cast<std::size_t>(count);
            std::vector<std::array<Vec3, 3>> pieces;
            for (std::size_t i = 0; i + 1 < run.at.size(); ++i) pieces.push_back({run.at[i], run.at[i + 1], run.at[i + 1]});
            const NearestPoint segments(std::move(pieces));
            const bool open_start = !run.closed && !run.first, open_end = !run.closed && !run.last;

            // The picture at `x` beside the line and `along` it, in centimetres, for dots `texel` apart.
            const auto look = [&](double x, double along, double texel) -> Print {
                if ((open_start && along < 0.0) || (open_end && along > run.Length())) return {};
                double grown = WidthAt(run, along), shown = 1.0;
                for (const auto& [open, left] : {std::pair{open_start, along * 10.0}, std::pair{open_end, length_mm - along * 10.0}}) {
                    if (!open) continue;
                    if (line.taper_mm > 0.0) grown *= std::clamp(left / line.taper_mm, 0.0, 1.0);
                    if (line.fade_mm > 0.0) {
                        const double part = std::clamp(left / line.fade_mm, 0.0, 1.0);
                        shown *= part * part * (3.0 - 2.0 * part);
                    }
                }
                const double scale = line.size * grown;
                if (!(scale > 0.0)) return {};
                const double across = (way.flip ? -x : x) * 10.0 / scale;
                if (std::abs(across) > alpha.width_mm / 2.0) return {};
                const double in = along * 10.0 - period * std::floor(along * 10.0 / period) - period / 2.0;
                const double up = line.step_mm ? in / line.size : in * alpha.length_mm / period;
                Print print = alpha.At(across, up, texel * 2.5 / scale, false, !line.step_mm);
                print.mm *= shown * scale * line.depth, print.cover *= shown;
                return print;
            };

            for (std::size_t i = 0; i < triangles.size(); ++i) {
                if (!(sides[i] > 0.0)) continue;
                const std::size_t t = U(triangles[i]);
                const auto& uv = surface.uv[t];
                const double texel = sides[i] / size, within = half * run.tip + texel;
                const std::array<Vec3, 3> corners = surface.Corners(t);
                const auto range = [&](double a, double b, double c) {
                    return std::pair{static_cast<std::int64_t>(std::clamp(std::ceil(std::min({a, b, c}) * size - 0.5), 0.0, static_cast<double>(size))),
                                     static_cast<std::int64_t>(std::clamp(std::floor(std::max({a, b, c}) * size - 0.5), -1.0, size - 1.0))};
                };
                const auto [left, right] = range(uv[0].u, uv[1].u, uv[2].u);
                const auto [top, bottom] = range(1.0 - uv[0].v, 1.0 - uv[1].v, 1.0 - uv[2].v);
                for (std::int64_t row = top; row <= bottom; ++row) {
                    for (std::int64_t column = left; column <= right; ++column) {
                        const std::array<double, 3> weights = WeightsAt(uv, (static_cast<double>(column) + 0.5) / size, (static_cast<double>(row) + 0.5) / size);
                        const std::size_t at = static_cast<std::size_t>(row) * size + static_cast<std::size_t>(column);
                        if (!(std::min({weights[0], weights[1], weights[2]}) >= -1e-9) || printed[at] == run_number) continue;
                        Vec3 normal = Unit(Blend(surface.normals[t], weights));
                        if (!(uv::Length(normal) > 0.0)) normal = skin.facing[t];
                        Passes(run, segments, Blend(corners, weights), normal, within, found, passes);
                        for (const Beside& beside : passes) {
                            const double faces = Dot(normal, beside.normal), ends = Cos(line.bend), begins = Cos(std::max(0.0, line.bend - kFade));
                            const double fade = (line.bend < 180.0 ? std::clamp((faces - ends) / (begins - ends), 0.0, 1.0) : 1.0) / 16.0;
                            if (!(fade > 0.0)) continue;
                            Print print;
                            for (int a = 0; a < 16; ++a) {
                                const Print one = look(beside.x + ((a % 4 + 0.5) / 4.0 - 0.5) * texel, beside.along + ((a / 4 + 0.5) / 4.0 - 0.5) * texel, texel);
                                print.mm += one.mm, print.cover += one.cover;
                            }
                            print.mm *= fade, print.cover *= fade;
                            if (!(print.cover > 0.0)) continue;
                            if (printed[at] != run_number) ++sheet.texels.back();
                            printed[at] = run_number;
                            sheet.texel_mm = std::max(sheet.texel_mm, texel * 10.0);
                            print = Over({sheet.mm[at], sheet.cover[at]}, print, line.overlap);
                            sheet.mm[at] = static_cast<float>(print.mm), sheet.cover[at] = static_cast<float>(print.cover);
                            sheet.relief[at] = static_cast<float>(print.mm * 10.0 / sides[i]);
                            deep = std::max(deep, std::abs(sheet.relief[at]));
                        }
                    }
                }
            }
        }
        if (sheet.texels.back() == 0) problems += (problems.empty() ? "" : "\n") + name + ": it prints on no texel: its picture is empty, or the UV there has no room on the sheet";
        sheet.Deep(name, deep);
    }
    if (!problems.empty()) throw SurfaceError(problems);
    sheet.Pad(Rasterize(surface, material, size));
    return out;
}

}  // namespace uzp::surface
