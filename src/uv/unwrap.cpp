#include "uv/unwrap.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <tuple>

#include "export/png_writer.h"
#include "uv/flatten.h"

namespace uzp::uv {

namespace {

using core::json::Array;
using core::json::Object;
using core::json::Value;

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }

double Metres(const mesh::TexturingMesh& mesh) {
    return mesh.units.source_meters_per_unit > 0.0 ? mesh.units.source_meters_per_unit : 0.01;
}

Vec3 Linear(const mesh::Matrix4& m, Vec3 v) {
    return Vec3{m[0], m[1], m[2]} * v.x + Vec3{m[4], m[5], m[6]} * v.y + Vec3{m[8], m[9], m[10]} * v.z;
}

/// The up axis of the file's scene.
Vec3 SceneUp(const mesh::TexturingMesh& mesh) {
    std::string name = "+y";
    if (const auto axes = mesh.flags.format_details.find("axes"); axes != mesh.flags.format_details.end()) {
        name = std::get<std::string>(std::get<Object>(axes->second.data).at("up").data);
    }
    const double sign = name[0] == '-' ? -1.0 : 1.0;
    if (name.ends_with("x")) return {sign, 0.0, 0.0};
    if (name.ends_with("z")) return {0.0, 0.0, sign};
    return {0.0, name.ends_with("y") ? sign : 1.0, 0.0};
}

double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

/// v on the steps of 2^-24, which 1 - v keeps: glTF's flip then loses nothing.
float Steps(double v) { return static_cast<float>(std::round(v * 16777216.0) / 16777216.0); }

/// Four figures: the report is read by people.
double Short(double v) { return std::round(v * 1e4) / 1e4; }

}  // namespace

SceneMesh Scene(const mesh::TexturingMesh& mesh, bool weld) {
    SceneMesh out;
    const double metres = Metres(mesh);
    for (std::size_t o = 0; o < mesh.objects.size(); ++o) {
        const mesh::Object& object = mesh.objects[o];
        if (object.triangles.empty()) continue;
        const mesh::Matrix4& m = object.transform;
        const double volume = Dot(Cross(Vec3{m[0], m[1], m[2]}, Vec3{m[4], m[5], m[6]}), Vec3{m[8], m[9], m[10]});
        if (!(volume > 0.0)) throw UvError("object '" + object.name + "' is flat or mirrored: apply its transform first");
        const Vec3 origin{m[12], m[13], m[14]};
        std::map<std::uint32_t, std::int32_t> by_index;
        std::map<std::tuple<float, float, float>, std::int32_t> by_place;
        for (const mesh::Triangle& t : object.triangles) {
            Tri triangle{};
            for (std::size_t k = 0; k < 3; ++k) {
                const std::uint32_t position = mesh.corners[t.corners[k]].position;
                const auto next = static_cast<std::int32_t>(out.piece.points.size());
                const auto [known, added] = by_index.try_emplace(position, next);
                if (added) {
                    const mesh::Float3 p = mesh.positions[position];
                    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) throw UvError("a position is not a number");
                    if (weld) known->second = by_place.try_emplace({p.x + 0.0f, p.y + 0.0f, p.z + 0.0f}, next).first->second;
                    if (known->second == next) {
                        out.piece.points.push_back((origin + Linear(m, {p.x, p.y, p.z})) * metres);
                        out.source.push_back(static_cast<std::int32_t>(position));
                    } else {
                        std::int32_t& source = out.source[U(known->second)];
                        source = std::min(source, static_cast<std::int32_t>(position));
                    }
                }
                triangle[k] = known->second;
            }
            out.piece.triangles.push_back(triangle);
            out.object.push_back(static_cast<std::int32_t>(o));
        }
    }
    if (out.piece.triangles.empty()) throw UvError("the mesh has no triangle");
    return out;
}

namespace {

/// Some triangles as a piece of their own; `point` maps their points to the piece's.
Piece Part(const Piece& whole, const std::vector<std::int32_t>& triangles, std::map<std::int32_t, std::int32_t>& point) {
    Piece out;
    for (const std::int32_t f : triangles) {
        Tri t{};
        for (std::size_t k = 0; k < 3; ++k) {
            const std::int32_t p = whole.triangles[U(f)][k];
            const auto [it, added] = point.try_emplace(p, static_cast<std::int32_t>(out.points.size()));
            if (added) out.points.push_back(whole.points[U(p)]);
            t[k] = it->second;
        }
        out.triangles.push_back(t);
    }
    return out;
}

}  // namespace

std::vector<IslandRecord> ConnectedParts(const SceneMesh& scene, const PartsFile& parts) {
    if (parts.face_part.size() != scene.piece.triangles.size()) {
        throw UvError("face_part has " + std::to_string(parts.face_part.size()) + " faces, the mesh " +
                      std::to_string(scene.piece.triangles.size()));
    }
    std::vector<std::vector<std::int32_t>> faces(parts.parts.size());
    for (std::size_t f = 0; f < parts.face_part.size(); ++f) faces[U(parts.face_part[f])].push_back(static_cast<std::int32_t>(f));
    std::vector<IslandRecord> out;
    for (std::size_t p = 0; p < faces.size(); ++p) {
        std::map<std::int32_t, std::int32_t> point;
        const std::string& name = parts.parts[p].name;
        try {
            const auto [component, count] = Components(Part(scene.piece, faces[p], point));
            const std::size_t first = out.size();
            for (std::size_t i = 0; i < count; ++i) {
                IslandRecord& island = out.emplace_back();
                island.name = count > 1 ? name + "#" + std::to_string(i + 1) : name;
                island.part = static_cast<std::int32_t>(p);
            }
            for (std::size_t f = 0; f < faces[p].size(); ++f) out[first + U(component[f])].triangles.push_back(faces[p][f]);
        } catch (const UvError& e) {
            throw UvError("part '" + name + "': " + e.what());
        }
    }
    return out;
}

Unwrapped Unwrap(const mesh::TexturingMesh& mesh, const SceneMesh& scene, const PartsFile& parts, unsigned workers) {
    Unwrapped out;
    double start = Now();
    out.islands = ConnectedParts(scene, parts);
    const Vec3 scene_up = SceneUp(mesh);
    const auto direction = [&](std::size_t triangle, const std::optional<Vec3>& own, const std::optional<Vec3>& all) {
        const std::optional<Vec3>& given = own ? own : all;
        if (!given) return scene_up;
        const Vec3 turned = Linear(mesh.objects[U(scene.object[triangle])].transform, *given);
        return turned * (1.0 / Length(turned));
    };
    std::vector<Vec3> from;
    for (std::size_t f = 0; f < scene.piece.triangles.size(); ++f) {
        if (!(Area(scene.piece, f) > 0.0)) throw UvError("face " + std::to_string(f) + " has no area");
        from.push_back(direction(f, parts.parts[U(parts.face_part[f])].seen_from, parts.seen_from));
    }
    const std::vector<double> visible = Visibility(scene.piece, from, workers);

    // Listed edges go to the parts that hold them; one that no part holds is a mistake of the list.
    std::map<std::int32_t, std::int32_t> point_of;
    for (std::size_t p = 0; p < scene.source.size(); ++p) point_of[scene.source[p]] = static_cast<std::int32_t>(p);
    std::map<std::uint32_t, std::int32_t> point_at;  // every position the triangles use
    {
        std::size_t f = 0;
        for (const mesh::Object& object : mesh.objects) {
            for (const mesh::Triangle& t : object.triangles) {
                for (std::size_t k = 0; k < 3; ++k) point_at[mesh.corners[t.corners[k]].position] = scene.piece.triangles[f][k];
                ++f;
            }
        }
    }
    using Pair = std::pair<std::int32_t, std::int32_t>;
    const auto ordered = [](std::int32_t a, std::int32_t b) { return Pair{std::min(a, b), std::max(a, b)}; };
    enum : char { kSeam = 1, kNotSeam = 2, kMet = 4 };
    std::map<Pair, char> listed;
    for (const auto& [list, mark] : {std::pair{&parts.seams, kSeam}, {&parts.not_seams, kNotSeam}}) {
        for (const auto& [a, b] : *list) {
            const auto at_a = point_at.find(static_cast<std::uint32_t>(a)), at_b = point_at.find(static_cast<std::uint32_t>(b));
            if (at_a == point_at.end() || at_b == point_at.end()) {
                throw UvError("the listed edge " + std::to_string(a) + "-" + std::to_string(b) + " names a position no triangle uses");
            }
            listed[ordered(at_a->second, at_b->second)] |= mark;
        }
    }
    for (const auto& [edge, mark] : listed) {
        if (mark == (kSeam | kNotSeam)) throw UvError("an edge is in seams and in not_seams");
    }

    std::vector<Piece> pieces;
    std::vector<PartRules> rules;
    for (const IslandRecord& island : out.islands) {
        std::map<std::int32_t, std::int32_t> point;
        const Piece joined = Part(scene.piece, island.triangles, point);
        const Topology edges = BuildTopology(joined);
        // Two fans of triangles that meet in one point alone get a point each.
        pieces.push_back(Open(joined, edges, std::vector<char>(edges.edges.size(), 0)).piece);
        const PartSpec& spec = parts.parts[U(island.part)];
        PartRules& rule = rules.emplace_back();
        rule.density = spec.density;
        rule.cuts = spec.cuts;
        rule.stretch = parts.stretch;
        rule.up = direction(U(island.triangles[0]), spec.up, parts.up);
        rule.seams.open_borders = spec.open_borders;
        for (const std::int32_t f : island.triangles) rule.seams.visible.push_back(visible[U(f)]);
        if (listed.empty()) continue;
        for (const Edge& edge : BuildTopology(pieces.back()).edges) {
            if (edge.border()) continue;  // a border is a seam already
            const auto whole = [&](std::int32_t p) {
                return scene.piece.triangles[U(island.triangles[U(edge.face[0])])][static_cast<std::size_t>(
                    std::ranges::find(pieces.back().triangles[U(edge.face[0])], p) - pieces.back().triangles[U(edge.face[0])].begin())];
            };
            const auto it = listed.find(ordered(whole(edge.a), whole(edge.b)));
            if (it == listed.end()) continue;
            it->second |= kMet;
            ((it->second & kSeam) ? rule.seams.seams : rule.seams.not_seams).emplace_back(edge.a, edge.b);
        }
    }
    for (const auto& [edge, mark] : listed) {
        if (mark & kMet) continue;
        // On the border of a part a seam is there already; anything else is not an edge inside a part.
        bool border = false;
        for (std::size_t f = 0; f < scene.piece.triangles.size() && !border; ++f) {
            const Tri& t = scene.piece.triangles[f];
            for (std::size_t k = 0; k < 3; ++k) border |= ordered(t[k], t[(k + 1) % 3]) == edge;
        }
        const std::string name = std::to_string(scene.source[U(edge.first)]) + "-" + std::to_string(scene.source[U(edge.second)]);
        if (!border) throw UvError("the listed edge " + name + " is not an edge of the mesh");
        if (mark & kNotSeam) throw UvError("the edge " + name + " of not_seams is a border of its part, always a seam");
    }

    std::vector<Island> islands(pieces.size());
    std::vector<std::size_t> order(pieces.size());  // the largest first: they take the longest
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) { return pieces[a].triangles.size() > pieces[b].triangles.size(); });
    ParallelFor(pieces.size(), workers, [&](std::size_t i) {
        const std::size_t p = order[i];
        try {
            islands[p] = MakeIsland(pieces[p], rules[p], std::min(workers, 4u));
        } catch (const UvError& e) {
            throw UvError("part '" + out.islands[p].name + "': " + e.what());
        }
    });
    out.unwrap_seconds = Now() - start;
    start = Now();
    const Packing packing = Pack(islands, parts.pack, workers);
    out.pack_seconds = Now() - start;
    out.uv.resize(scene.piece.triangles.size());
    for (std::size_t i = 0; i < islands.size(); ++i) {
        out.islands[i].extra_cuts = islands[i].extra_cuts;
        out.islands[i].seam_length = islands[i].seam_length;
        for (std::size_t t = 0; t < islands[i].uv.size(); ++t) {
            for (std::size_t k = 0; k < 3; ++k) {
                const Vec2 p = islands[i].uv[t][k] * packing.scale + packing.offset[i];
                out.uv[U(out.islands[i].triangles[t])][k] = {Steps(p.x), Steps(p.y)};
            }
        }
    }
    return out;
}

core::json::Object Report(const SceneMesh& scene, const std::vector<std::array<mesh::Float2, 3>>& uv,
                          const PartsFile& parts, const std::vector<IslandRecord>& islands, bool& passed) {
    CheckInput input{scene.piece.points, scene.piece.triangles, {}, parts.pack.sheet};
    for (const auto& t : uv) input.uv.push_back({Vec2{t[0].u, t[0].v}, Vec2{t[1].u, t[1].v}, Vec2{t[2].u, t[2].v}});
    const CheckResult whole = Check(input);
    Array samples;
    for (const auto& [a, b] : whole.overlap_samples) samples.push_back(Array{a, b});
    const auto stretch = [](const std::array<double, 4>& q, double over) {
        return Object{{"p50", Short(q[0])}, {"p90", Short(q[1])}, {"p95", Short(q[2])}, {"p99", Short(q[3])}, {"over_2", Short(over)}};
    };
    Object out;
    out["sheet"] = Object{
        {"size", parts.pack.sheet},
        {"triangles", static_cast<std::int64_t>(whole.triangles)},
        {"islands", static_cast<std::int64_t>(whole.islands)},
        {"overlapping_pairs", static_cast<std::int64_t>(whole.overlapping_pairs)},
        {"overlap_samples", std::move(samples)},
        {"flipped", static_cast<std::int64_t>(whole.flipped)},
        {"zero_area", static_cast<std::int64_t>(whole.empty)},
        {"outside", static_cast<std::int64_t>(whole.outside)},
        {"gap_px", Short(whole.gap)},
        {"border_px", Short(whole.border)},
        {"stretch", stretch(whole.stretch, whole.over_two)},
        {"px_per_cm", Object{{"p10", Short(whole.density[0])}, {"p50", Short(whole.density[1])}, {"p90", Short(whole.density[2])}}},
        {"used", Short(whole.used)},
    };
    Array checks;
    passed = true;
    const auto check = [&](const char* name, double value, const char* needs, double limit) {
        const bool pass = *needs == '=' ? value == limit : *needs == '<' ? value <= limit : value >= limit;
        passed &= pass;
        checks.push_back(Object{{"name", name}, {"value", Short(value)}, {"needs", needs}, {"limit", limit}, {"pass", pass}});
    };
    if (!islands.empty()) check("islands", static_cast<double>(whole.islands), "=", static_cast<double>(islands.size()));
    check("overlapping_pairs", static_cast<double>(whole.overlapping_pairs), "=", 0.0);
    check("flipped", static_cast<double>(whole.flipped), "=", 0.0);
    check("zero_area", static_cast<double>(whole.empty), "=", 0.0);
    check("outside", static_cast<double>(whole.outside), "=", 0.0);
    // A texel's thousandth is the noise of the stored numbers at the sheet's far end.
    check("gap_px", whole.gap + 1e-3, ">=", parts.pack.gap);
    check("border_px", whole.border + 1e-3, ">=", parts.pack.border);
    check("stretch_p90", whole.stretch[1], "<=", parts.limits.stretch_p90);
    check("stretch_over_2", whole.over_two, "<=", parts.limits.over_two);
    check("used", whole.used, ">=", parts.limits.used);
    out["checks"] = std::move(checks);
    out["passed"] = passed;

    Array list;
    for (const IslandRecord& island : islands) {
        const PartSpec& spec = parts.parts[U(island.part)];
        std::vector<double> ratio, weight;
        double area = 0.0, flat = 0.0, over = 0.0;
        Vec2 low{1e9, 1e9}, high{-1e9, -1e9};
        for (const std::int32_t f : island.triangles) {
            const double solid = Area(scene.piece, U(f));
            const auto& t = input.uv[U(f)];
            ratio.push_back(whole.ratio[U(f)]);
            weight.push_back(solid);
            area += solid;
            flat += std::fabs(Cross(t[1] - t[0], t[2] - t[0])) / 2.0;
            if (whole.ratio[U(f)] > 2.0) over += solid;
            for (const Vec2 p : t) {
                low = {std::min(low.x, p.x), std::min(low.y, p.y)};
                high = {std::max(high.x, p.x), std::max(high.y, p.y)};
            }
        }
        const std::array<std::uint8_t, 3> colour = PartColour(island.part);
        char hex[8];
        std::snprintf(hex, sizeof(hex), "#%02x%02x%02x", colour[0], colour[1], colour[2]);
        const std::array<double, 4> q{WeightedQuantile(ratio, weight, 0.5), WeightedQuantile(ratio, weight, 0.9),
                                      WeightedQuantile(ratio, weight, 0.95), WeightedQuantile(ratio, weight, 0.99)};
        list.push_back(Object{
            {"name", island.name},
            {"part", spec.name},
            {"colour", hex},
            {"triangles", static_cast<std::int64_t>(island.triangles.size())},
            {"area_cm2", Short(area * 1e4)},
            {"density", spec.density},
            {"px_per_cm", Short(std::sqrt(flat / area) * parts.pack.sheet / 100.0)},
            {"stretch", stretch(q, over / area)},
            {"extra_cuts", island.extra_cuts},
            {"seam_cm", Short(island.seam_length * 100.0)},
            {"box", Array{Short(low.x), Short(low.y), Short(high.x), Short(high.y)}},
        });
    }
    out["parts"] = std::move(list);
    return out;
}

std::array<std::uint8_t, 3> PartColour(std::int32_t index) {
    // Hues a golden angle apart, in three lightnesses.
    const double hue = std::fmod(0.61803398875 * index, 1.0) * 6.0, light = 0.95 - 0.17 * (index / 3 % 3);
    std::array<std::uint8_t, 3> out{};
    for (std::size_t c = 0; c < 3; ++c) {
        const double k = std::fmod(hue + (c == 0 ? 0.0 : c == 1 ? 4.0 : 2.0), 6.0);
        const double v = std::clamp(std::fabs(k - 3.0) - 1.0, 0.0, 1.0);
        out[c] = static_cast<std::uint8_t>(std::lround(255.0 * light * (0.3 + 0.7 * v)));
    }
    return out;
}

std::string LayoutPicture(const std::vector<std::array<mesh::Float2, 3>>& uv, const std::vector<IslandRecord>& islands,
                          int size) {
    const auto side = static_cast<std::size_t>(size);
    std::vector<std::int32_t> owner(side * side, -1);
    for (std::size_t i = 0; i < islands.size(); ++i) {
        for (const std::int32_t f : islands[i].triangles) {
            std::array<Vec2, 3> t{};
            for (std::size_t k = 0; k < 3; ++k) t[k] = {uv[U(f)][k].u * size - 0.5, (1.0 - uv[U(f)][k].v) * size - 0.5};
            const auto low = [&](double Vec2::*c) { return std::max(0, static_cast<int>(std::ceil(std::min({t[0].*c, t[1].*c, t[2].*c})))); };
            const auto high = [&](double Vec2::*c) { return std::min(size - 1, static_cast<int>(std::floor(std::max({t[0].*c, t[1].*c, t[2].*c})))); };
            const double turn = Cross(t[1] - t[0], t[2] - t[0]) < 0.0 ? -1.0 : 1.0;
            for (int y = low(&Vec2::y); y <= high(&Vec2::y); ++y) {
                for (int x = low(&Vec2::x); x <= high(&Vec2::x); ++x) {
                    const Vec2 p{static_cast<double>(x), static_cast<double>(y)};
                    bool in = true;
                    for (std::size_t k = 0; k < 3; ++k) in &= turn * Cross(t[(k + 1) % 3] - t[k], p - t[k]) >= 0.0;
                    if (in) owner[static_cast<std::size_t>(y) * side + static_cast<std::size_t>(x)] = static_cast<std::int32_t>(i);
                }
            }
        }
    }
    exporter::PngImage image;
    image.width = image.height = static_cast<std::uint32_t>(size);
    image.channels = 3;
    image.bitDepth = 8;
    image.samples.reserve(3 * side * side);
    for (std::size_t y = 0; y < side; ++y) {
        for (std::size_t x = 0; x < side; ++x) {
            const std::int32_t i = owner[y * side + x];
            if (i < 0) {
                image.samples.insert(image.samples.end(), {28, 28, 32});
                continue;
            }
            const auto other = [&](std::size_t at) { return owner[at] != i; };
            const bool edge = x == 0 || y == 0 || x + 1 == side || y + 1 == side || other(y * side + x - 1) ||
                              other(y * side + x + 1) || other((y - 1) * side + x) || other((y + 1) * side + x);
            for (const std::uint8_t c : PartColour(islands[U(i)].part)) {
                image.samples.push_back(static_cast<std::uint16_t>(edge ? c / 3 : c));
            }
        }
    }
    return exporter::EncodePng(image);
}

}  // namespace uzp::uv
