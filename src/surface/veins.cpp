#include "surface/veins.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <format>
#include <functional>
#include <queue>
#include <utility>

#include "surface/grain.h"
#include "surface/nearest.h"

namespace uzp::surface {

namespace {

constexpr double kInfinity = std::numeric_limits<double>::infinity();
constexpr double kMostTriangles = 3e6;
constexpr double kFlow = 0.44;  ///< the thickness grows with this power of the flow

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }

double Ease(double v, double from, double to) {
    const double t = std::clamp((v - from) / (to - from), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

/// A number per edge, in one block of memory: a mesh of a creature has millions of them.
class Edges {
public:
    explicit Edges(std::size_t triangles) : m_keys(std::bit_ceil(triangles * 4 + 1), kFree), m_values(m_keys.size()) {}

    /// The number of the edge between two points, and whether it is new: then it is `first`.
    std::pair<std::int32_t&, bool> At(std::int32_t a, std::int32_t b, std::int32_t first) {
        const auto [low, high] = std::minmax(a, b);
        const std::uint64_t key = static_cast<std::uint64_t>(low) << 32 | static_cast<std::uint64_t>(high);
        std::size_t at = (key * 0x9e3779b97f4a7c15u >> 20) & (m_keys.size() - 1);
        while (m_keys[at] != kFree && m_keys[at] != key) at = (at + 1) & (m_keys.size() - 1);
        const bool added = m_keys[at] == kFree;
        if (added) m_keys[at] = key, m_values[at] = first;
        return {m_values[at], added};
    }

private:
    static constexpr std::uint64_t kFree = ~std::uint64_t{0};
    std::vector<std::uint64_t> m_keys;
    std::vector<std::int32_t> m_values;
};

/// The triangles of the mesh divided until no edge is longer than a length, each with its UV and the one it came from.
struct Fine {
    struct Piece {
        Tri corners;
        std::array<mesh::Float2, 3> uv;
        std::size_t parent = 0;
    };
    std::vector<Vec3> points;
    std::vector<Piece> pieces;
};

Fine Divide(const Surface& surface, const std::vector<char>& grow, double longest) {
    Fine out;
    out.points = surface.points;
    std::vector<Fine::Piece> open, next;
    for (std::size_t t = 0; t < surface.triangles.size(); ++t) {
        if (grow[t]) open.push_back({surface.triangles[t], surface.uv[t], t});
    }
    // Whether an edge is divided is up to its length alone, so both its triangles agree, and one whose edges are
    // all short enough is done.
    while (!open.empty()) {
        next.clear();
        Edges middles(open.size());
        const auto middle = [&](std::int32_t a, std::int32_t b) {
            const Vec3 from = out.points[U(std::min(a, b))], to = out.points[U(std::max(a, b))];
            if (Length(from - to) <= longest) return -1;
            const auto [found, added] = middles.At(a, b, static_cast<std::int32_t>(out.points.size()));
            if (added) out.points.push_back((from + to) * 0.5);
            return found;
        };
        for (const Fine::Piece& piece : open) {
            Tri t = piece.corners;
            std::array<mesh::Float2, 3> uv = piece.uv;
            std::array<std::int32_t, 3> m{middle(t[0], t[1]), middle(t[1], t[2]), middle(t[2], t[0])};
            const auto cut = std::ranges::count_if(m, [](std::int32_t v) { return v >= 0; });
            // One edge to divide becomes the first, one to keep the last.
            while ((cut == 1 && m[0] < 0) || (cut == 2 && m[2] >= 0)) {
                std::ranges::rotate(t, t.begin() + 1);
                std::ranges::rotate(uv, uv.begin() + 1);
                std::ranges::rotate(m, m.begin() + 1);
            }
            const auto between = [&uv](std::size_t a, std::size_t b) { return mesh::Float2{(uv[a].u + uv[b].u) * 0.5f, (uv[a].v + uv[b].v) * 0.5f}; };
            const mesh::Float2 ab = between(0, 1), bc = between(1, 2), ca = between(2, 0);
            const auto add = [&](Tri corners, std::array<mesh::Float2, 3> places) { next.push_back({corners, places, piece.parent}); };
            if (cut == 0) {
                out.pieces.push_back(piece);
            } else if (cut == 1) {
                add({t[0], m[0], t[2]}, {uv[0], ab, uv[2]});
                add({m[0], t[1], t[2]}, {ab, uv[1], uv[2]});
            } else if (cut == 2) {
                add({m[0], t[1], m[1]}, {ab, uv[1], bc});
                add({t[0], m[0], m[1]}, {uv[0], ab, bc});
                add({t[0], m[1], t[2]}, {uv[0], bc, uv[2]});
            } else {
                add({t[0], m[0], m[2]}, {uv[0], ab, ca});
                add({m[0], t[1], m[1]}, {ab, uv[1], bc});
                add({m[2], m[1], t[2]}, {ca, bc, uv[2]});
                add({m[0], m[1], m[2]}, {ab, bc, ca});
            }
        }
        open.swap(next);
    }
    return out;
}

/// The points next to each: over an edge, and across it to the corner of the other triangle.
struct Links {
    std::vector<std::uint32_t> first, to;
};

Links LinksOf(std::size_t points, const std::vector<Tri>& triangles) {
    std::vector<std::pair<std::int32_t, std::int32_t>> pairs;
    pairs.reserve(triangles.size() * 3);
    Edges facing(triangles.size());  // the corner that faces an edge
    for (const Tri& t : triangles) {
        for (std::size_t k = 0; k < 3; ++k) {
            const std::int32_t a = t[k], b = t[(k + 1) % 3], corner = t[(k + 2) % 3];
            const auto [other, added] = facing.At(a, b, corner);
            if (added) {
                pairs.emplace_back(a, b);
            } else if (other != corner) {
                pairs.emplace_back(other, corner);
            }
        }
    }
    Links out;
    out.first.assign(points + 1, 0);
    for (const auto& [a, b] : pairs) ++out.first[U(a) + 1], ++out.first[U(b) + 1];
    for (std::size_t v = 0; v < points; ++v) out.first[v + 1] += out.first[v];
    out.to.resize(pairs.size() * 2);
    std::vector<std::uint32_t> next(out.first.begin(), out.first.end() - 1);
    for (const auto& [a, b] : pairs) {
        out.to[next[U(a)]++] = static_cast<std::uint32_t>(b);
        out.to[next[U(b)]++] = static_cast<std::uint32_t>(a);
    }
    return out;
}

}  // namespace

Veins::Veins(const Surface& surface, const Tree& tree, const std::vector<char>& grow, const GroundAt& ground) {
    double area = 0.0;
    std::vector<std::array<Vec3, 3>> coarse;
    for (std::size_t t = 0; t < surface.triangles.size(); ++t) {
        if (!grow[t]) continue;
        coarse.push_back(surface.Corners(t));
        area += 0.5 * Length(Cross(coarse.back()[1] - coarse.back()[0], coarse.back()[2] - coarse.back()[0]));
    }
    // A mesh whose edges end between h/2 and h has some 4.5 triangles per h x h.
    const double finest = std::sqrt(4.5 * area / kMostTriangles), longest = std::max(tree.spacing / 8.0, finest);
    if (longest > tree.spacing / 3.0) throw SurfaceError(std::format("has a tree.cm that is too small for a surface of this size: the least is {:.3g}", 3.01 * finest));
    const Fine fine = Divide(surface, grow, longest);

    const std::size_t count = fine.points.size();
    std::vector<unsigned char> is(count, 0);
    std::vector<Tri> triangles;
    for (const Fine::Piece& piece : fine.pieces) {
        const auto& uv = piece.uv;
        const unsigned char here = ground(piece.parent, {(uv[0].u + uv[1].u + uv[2].u) / 3.0f, (uv[0].v + uv[1].v + uv[2].v) / 3.0f});
        if (here == 0) continue;
        triangles.push_back(piece.corners);
        for (const std::int32_t v : piece.corners) is[U(v)] |= here;
    }
    std::vector<std::int32_t> used, painted, start;
    for (std::size_t v = 0; v < count; ++v) {
        if (is[v] != 0) used.push_back(static_cast<std::int32_t>(v));
        if (is[v] & kPainted) painted.push_back(static_cast<std::int32_t>(v));
        if (is[v] & kTrunks) start.push_back(static_cast<std::int32_t>(v));
    }
    if (painted.empty()) throw SurfaceError("is on nothing the mesh has");

    std::vector<std::int32_t> roots;
    for (const std::array<double, 3>& p : tree.points) {
        const Vec3 at{p[0], p[1], p[2]};
        roots.push_back(*std::ranges::min_element(used, {}, [&](std::int32_t v) { return Length(fine.points[U(v)] - at); }));
    }
    if (roots.empty()) roots = Apart(fine.points, start, tree.trunks.value_or(4.0 * tree.spacing), tree.seed + 1);
    if (roots.empty()) throw SurfaceError("has nothing to grow from: no point of the surface is of tree.from");
    trunks = roots.size();

    // The cheapest way of every point to a trunk. A trunk starts a little late, so that no two are alike.
    std::vector<float> ground_noise(count, 0.0f);
    Grain wide, narrow;
    wide.cell.fill(0.35 * tree.spacing), wide.seed = tree.seed + 101;
    narrow.cell.fill(0.12 * tree.spacing), narrow.seed = tree.seed + 102, narrow.octaves = 2;
    ForRanges(used.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t i = first; i < last; ++i) {
            const Vec3 p = fine.points[U(used[i])];
            ground_noise[U(used[i])] = static_cast<float>(0.7 * NoiseAt(p, wide) + 0.3 * NoiseAt(p, narrow));
        }
    });
    const Links links = LinksOf(count, triangles);
    std::vector<double> way(count, kInfinity);
    std::vector<std::int32_t> before(count, -1);
    using Entry = std::pair<double, std::int32_t>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> front;
    for (std::size_t r = 0; r < roots.size(); ++r) {
        const double late = 0.4 * tree.spacing * Random(tree.seed + 2, r);
        if (late >= way[U(roots[r])]) continue;
        way[U(roots[r])] = late;
        front.emplace(late, roots[r]);
    }
    while (!front.empty()) {
        const auto [reached_at, v] = front.top();
        front.pop();
        if (reached_at > way[U(v)]) continue;
        for (std::uint32_t i = links.first[U(v)]; i < links.first[U(v) + 1]; ++i) {
            const std::uint32_t to = links.to[i];
            const double dear = 0.25 + 5.0 * Ease(0.5 * (static_cast<double>(ground_noise[U(v)]) + ground_noise[to]), 0.32, 0.68);
            const double arrival = reached_at + Length(fine.points[to] - fine.points[U(v)]) * dear;
            if (arrival >= way[to]) continue;
            way[to] = arrival;
            before[to] = v;
            front.emplace(arrival, static_cast<std::int32_t>(to));
        }
    }
    std::vector<std::int32_t> open;
    for (const std::int32_t v : painted) {
        if (way[U(v)] < kInfinity) open.push_back(v);
    }
    reached = static_cast<double>(open.size()) / static_cast<double>(painted.size());

    // The ends, and without the twigs that would be only stubs beside a vein.
    std::vector<std::int32_t> tips = Apart(fine.points, open, tree.spacing, tree.seed + 3);
    for (int pass = 0; pass < 3; ++pass) {
        std::vector<char> on(count, 0);
        std::vector<int> branches(count, 0);
        for (const std::int32_t tip : tips) {
            for (std::int32_t v = tip; v >= 0 && !on[U(v)]; v = before[U(v)]) {
                on[U(v)] = 1;
                if (before[U(v)] >= 0) ++branches[U(before[U(v)])];
            }
        }
        const std::size_t had = tips.size();
        std::erase_if(tips, [&](std::int32_t tip) {
            if (branches[U(tip)] > 0) return false;
            double alone = 0.0;
            std::int32_t v = tip;
            for (; before[U(v)] >= 0 && branches[U(before[U(v)])] < 2; v = before[U(v)]) alone += Length(fine.points[U(v)] - fine.points[U(before[U(v)])]);
            return alone <= 0.4 * tree.spacing;
        });
        if (tips.size() == had) break;
    }
    ends = tips.size();

    std::vector<double> flow(count, 0.0);
    std::vector<char> on(count, 0);
    std::vector<std::int32_t> veins;
    for (std::size_t t = 0; t < tips.size(); ++t) {
        flow[U(tips[t])] += 0.5 + 1.1 * Random(tree.seed + 4, static_cast<std::uint64_t>(tips[t]));
        for (std::int32_t v = tips[t]; v >= 0 && !on[U(v)]; v = before[U(v)]) on[U(v)] = 1, veins.push_back(v);
    }
    std::ranges::sort(veins, [&](std::int32_t a, std::int32_t b) { return std::pair(way[U(a)], a) > std::pair(way[U(b)], b); });
    for (const std::int32_t v : veins) {
        if (before[U(v)] >= 0) flow[U(before[U(v)])] += flow[U(v)];
    }

    // The way over the edges of triangles is drawn smooth and laid back on the surface. A thick vein moves less than
    // the thin ones that join it.
    std::vector<Vec3> place = fine.points;
    for (int pass = 0; pass < 8; ++pass) {
        std::vector<Vec3> sum(count);
        std::vector<double> weight(count, 0.0);
        for (const std::int32_t v : veins) {
            const std::int32_t to = before[U(v)];
            if (to < 0) continue;
            const double through = flow[U(v)];
            sum[U(v)] = sum[U(v)] + place[U(to)] * through;
            sum[U(to)] = sum[U(to)] + place[U(v)] * through;
            weight[U(v)] += through;
            weight[U(to)] += through;
        }
        for (const std::int32_t v : veins) {
            if (weight[U(v)] > 0.0) place[U(v)] = place[U(v)] * 0.4 + sum[U(v)] * (0.6 / weight[U(v)]);
        }
    }
    const NearestPoint skin(coarse);
    std::vector<Vec3> normal(count);
    ForRanges(veins.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t i = first; i < last; ++i) {
            const std::size_t v = U(veins[i]);
            const NearestPoint::Hit hit = skin.Find(place[v], kInfinity);
            const std::array<Vec3, 3>& c = coarse[U(hit.triangle)];
            place[v] = Blend(c, hit.weights);
            normal[v] = Unit(Cross(c[1] - c[0], c[2] - c[0]));
        }
    });
    const auto half = [&](std::int32_t v) { return 0.5 * std::clamp(tree.least * std::pow(flow[U(v)], kFlow), tree.least, tree.most); };
    for (const std::int32_t v : veins) {
        const std::int32_t to = before[U(v)];
        if (to < 0) continue;
        stretches.push_back({place[U(v)], place[U(to)], Unit(normal[U(v)] + normal[U(to)]), half(v), half(to)});
        length += Length(place[U(v)] - place[U(to)]);
    }
}

VeinsWithin::VeinsWithin(const Veins& veins, double radii) : m_veins(veins), m_radii(radii), m_grid([&] {
    double most = 1e-6;
    for (const Veins::Stretch& s : veins.stretches) most = std::max(most, radii * std::max(s.at_a, s.at_b));
    return most;
}()) {
    for (std::size_t i = 0; i < veins.stretches.size(); ++i) {
        const Veins::Stretch& s = veins.stretches[i];
        const double reach = radii * std::max(s.at_a, s.at_b);
        const Vec3 out{reach, reach, reach};
        m_grid.Add(Vec3{std::min(s.a.x, s.b.x), std::min(s.a.y, s.b.y), std::min(s.a.z, s.b.z)} - out,
                   Vec3{std::max(s.a.x, s.b.x), std::max(s.a.y, s.b.y), std::max(s.a.z, s.b.z)} + out, static_cast<std::uint32_t>(i));
    }
}

VeinsWithin::Hit VeinsWithin::Find(Vec3 p, Vec3 normal) const {
    Hit out;
    m_grid.Around(p, 0, [&](std::uint32_t i) {
        const Veins::Stretch& s = m_veins.stretches[i];
        if (Dot(s.normal, normal) < 0.0) return;
        const Vec3 along = s.b - s.a;
        const double square = Dot(along, along);
        const double part = square > 0.0 ? std::clamp(Dot(p - s.a, along) / square, 0.0, 1.0) : 0.0;
        const double half = s.at_a + (s.at_b - s.at_a) * part;
        const double radii = Length(p - (s.a + along * part)) / half;
        if (radii < out.radii && radii <= m_radii) out = {radii, half};
    });
    return out;
}

}  // namespace uzp::surface
