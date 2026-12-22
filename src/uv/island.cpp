#include "uv/island.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <optional>

namespace uzp::uv {

namespace {

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }

constexpr FlattenOptions kTrial{120, 1e-3};
constexpr std::size_t kPlaces = 6;  // cuts tried from each way
constexpr std::size_t kWays = 2;    // ways to cut that go on, by each measure

/// The stretch that extra cuts go after: anisotropy, and half the change of scale.
double Badness(const Stretch& s) {
    return std::log(s.major / s.minor) + 0.5 * std::fabs(std::log(s.major * s.minor));
}

struct Trial {
    std::vector<char> cut;
    Flat flat;
    std::vector<double> badness;
    double mean = 0.0;
};

Trial Try(const SeamGraph& graph, std::vector<char> cut, const FlattenOptions& options) {
    Trial out{std::move(cut), {}, {}, 0.0};
    out.flat = Flatten(Open(graph.closed(), graph.topology(), out.cut).piece, graph.real(), options);
    double total = 0.0;
    for (std::size_t f = 0; f < out.flat.stretch.size(); ++f) {
        const double area = Area(out.flat.piece, f);
        out.badness.push_back(Badness(out.flat.stretch[f]));
        out.mean += area * out.badness.back();
        total += area;
    }
    out.mean /= total;
    return out;
}

/// The turn that points `up` up: the mean slope of the height along `up`, or the long axis of a
/// slender island that lies near it.
void Upright(const Flat& flat, Vec3 up, std::vector<Vec2>& uv) {
    Vec2 slope, middle;
    double total = 0.0;
    for (std::size_t f = 0; f < flat.piece.triangles.size(); ++f) {
        const Tri& t = flat.piece.triangles[f];
        const Vec2 a = uv[U(t[0])], p = uv[U(t[1])] - a, q = uv[U(t[2])] - a;
        const double h = Dot(flat.piece.points[U(t[0])], up);
        const double x = Dot(flat.piece.points[U(t[1])], up) - h, y = Dot(flat.piece.points[U(t[2])], up) - h;
        const double det = Cross(p, q), w = Area(flat.piece, f);
        slope = slope + Vec2{x * q.y - y * p.y, y * p.x - x * q.x} * (w / det);
        middle = middle + (a * 3.0 + p + q) * (w / 3.0);
        total += w;
    }
    middle = middle * (1.0 / total);
    double xx = 0.0, xy = 0.0, yy = 0.0;
    for (std::size_t f = 0; f < flat.piece.triangles.size(); ++f) {
        const Tri& t = flat.piece.triangles[f];
        const Vec2 c = (uv[U(t[0])] + uv[U(t[1])] + uv[U(t[2])]) * (1.0 / 3.0) - middle;
        const double w = Area(flat.piece, f) / total;
        xx += w * c.x * c.x;
        xy += w * c.x * c.y;
        yy += w * c.y * c.y;
    }
    const double angle = 0.5 * std::atan2(2.0 * xy, xx - yy);
    Vec2 axis{std::cos(angle), std::sin(angle)};
    const double spread = std::hypot((xx - yy) / 2.0, xy), mean = (xx + yy) / 2.0;
    const double slender = std::sqrt((mean + spread) / std::max(mean - spread, 1e-12 * mean));
    // A part that faces along `up` has no slope to speak of: its long axis stands up instead.
    const double steep = Length(slope) / total;
    Vec2 to = steep > 1e-3 ? slope * (1.0 / Length(slope)) : axis;
    if (Dot(axis, to) < 0.0) axis = axis * -1.0;
    if (steep < 0.05 || (slender > 1.6 && Dot(axis, to) > 0.35)) to = axis;
    for (Vec2& p : uv) p = {p.x * to.y - p.y * to.x, Dot(p, to)};
}

struct Found {
    Trial best;
    int extra_cuts = 0;
};

/// The base cut, and more cuts while the piece stretches too much and they help.
Found Search(const SeamGraph& graph, const PartRules& rules, unsigned workers) {
    Found out{Try(graph, graph.base(), kTrial)};
    Trial& best = out.best;
    // Rounds of one more cut each. A few ways to cut go on at a time, those of the least p90 and
    // those of the least mean: the cut that pays most now may leave nothing for the next ones.
    std::vector<Trial> ways{best};
    for (int round = 1; round <= rules.cuts && best.flat.p90 > rules.stretch && !ways.empty(); ++round) {
        std::vector<std::pair<std::size_t, std::vector<char>>> tries;  // the way it comes from, the cut
        for (std::size_t w = 0; w < ways.size(); ++w) {
            for (std::vector<char>& cut : graph.ExtraCuts(ways[w].cut, ways[w].badness, kPlaces)) {
                const auto same = [&](const auto& other) { return other.second == cut; };
                if (std::none_of(tries.begin(), tries.end(), same)) tries.emplace_back(w, std::move(cut));
            }
        }
        std::vector<std::optional<Trial>> done(tries.size());
        ParallelFor(tries.size(), workers, [&](std::size_t i) {
            try {
                done[i] = Try(graph, std::move(tries[i].second), kTrial);
            } catch (const UvError&) {  // this cut does not leave a disk that flattens
            }
        });
        std::vector<std::size_t> helps;
        for (std::size_t i = 0; i < done.size(); ++i) {
            if (!done[i]) continue;
            const Trial& from = ways[tries[i].first];
            const double p90 = done[i]->flat.p90, before = from.flat.p90;
            if (p90 < 0.96 * before || (done[i]->mean < 0.95 * from.mean && p90 < 1.02 * before)) helps.push_back(i);
        }
        std::vector<char> kept(done.size(), 0);
        const auto keep = [&](auto measure) {
            std::stable_sort(helps.begin(), helps.end(), [&](std::size_t x, std::size_t y) { return measure(*done[x]) < measure(*done[y]); });
            std::size_t left = kWays;
            for (const std::size_t i : helps) {
                if (left == 0) break;
                if (kept[i]) continue;
                kept[i] = 1;
                --left;
            }
        };
        keep([](const Trial& t) { return t.flat.p90; });
        keep([](const Trial& t) { return t.mean; });
        std::vector<Trial> next;
        for (std::size_t i = 0; i < done.size(); ++i) {
            if (!kept[i]) continue;
            next.push_back(std::move(*done[i]));
            if (next.back().flat.p90 < 0.98 * best.flat.p90) {
                best = next.back();
                out.extra_cuts = round;
            }
        }
        ways = std::move(next);
    }
    return out;
}

}  // namespace

Island MakeIsland(const Piece& piece, const PartRules& rules, unsigned workers) {
    std::optional<SeamGraph> graph(std::in_place, piece, rules.seams);
    Found found = Search(*graph, rules, workers);
    if (found.best.flat.p90 > rules.stretch && !rules.seams.open_borders) {
        SeamRules open = rules.seams;
        open.open_width = kOpenHole;
        std::optional<SeamGraph> wider(std::in_place, piece, open);
        if (wider->closed().triangles.size() != graph->closed().triangles.size()) {
            Found other = Search(*wider, rules, workers);
            if (other.best.flat.p90 < 0.98 * found.best.flat.p90) {
                graph.swap(wider);
                found = std::move(other);
            }
        }
    }
    Island out;
    out.extra_cuts = found.extra_cuts;
    const Flat flat = Try(*graph, found.best.cut, {}).flat;
    std::vector<Vec2> uv = flat.uv;
    Upright(flat, rules.up, uv);
    double area = 0.0;
    for (const Tri& t : flat.piece.triangles) area += Cross(uv[U(t[1])] - uv[U(t[0])], uv[U(t[2])] - uv[U(t[0])]) / 2.0;
    const double scale = rules.density * std::sqrt(TotalArea(flat.piece) / area);
    for (const Tri& t : flat.piece.triangles) {
        out.uv.push_back({uv[U(t[0])] * scale, uv[U(t[1])] * scale, uv[U(t[2])] * scale});
    }
    out.stretch = flat.stretch;
    out.p90 = flat.p90;
    out.iterations = flat.iterations;
    for (std::size_t e = 0; e < found.best.cut.size(); ++e) {
        if (found.best.cut[e] && graph->inside(e)) out.seam_length += graph->length(e);
    }
    return out;
}

std::pair<std::vector<std::int32_t>, std::size_t> Components(const Piece& piece) {
    std::vector<std::int32_t> parent(piece.triangles.size());
    std::iota(parent.begin(), parent.end(), 0);
    const auto find = [&](std::int32_t i) {
        while (parent[U(i)] != i) i = parent[U(i)] = parent[U(parent[U(i)])];
        return i;
    };
    for (const Edge& e : BuildTopology(piece).edges) {
        if (e.border()) continue;
        const std::int32_t a = find(e.face[0]), b = find(e.face[1]);
        parent[U(std::max(a, b))] = std::min(a, b);
    }
    std::vector<std::int32_t> id(parent.size(), -1);
    std::size_t count = 0;
    for (std::size_t f = 0; f < parent.size(); ++f) {
        const std::size_t root = U(find(static_cast<std::int32_t>(f)));
        if (id[root] < 0) id[root] = static_cast<std::int32_t>(count++);
        id[f] = id[root];
    }
    return {id, count};
}

}  // namespace uzp::uv
