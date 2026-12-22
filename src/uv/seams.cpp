#include "uv/seams.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <queue>
#include <string>

namespace uzp::uv {

namespace {

constexpr double kNever = 1e6;  // the cost factor of an edge that must stay whole
/// The cost factor of the rim of a closed hole, a border already. A path that meets the hole follows
/// the rim to where the cut meets it first: a cut that met the hole twice would part the piece there.
constexpr double kRim = 1e-9;
constexpr double kFar = std::numeric_limits<double>::infinity();
/// A piece with one border is a cone when its far point is this far from the border, squared, in
/// areas of the piece (a disk: 0.32); it gets one cut from the tip.
constexpr double kCone = 0.35;

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }

std::int32_t Find(std::vector<std::int32_t>& parent, std::int32_t i) {
    while (parent[U(i)] != i) {
        parent[U(i)] = parent[U(parent[U(i)])];
        i = parent[U(i)];
    }
    return i;
}

}  // namespace

SeamGraph::SeamGraph(const Piece& piece, SeamRules rules) {
    CloseHoles(piece, rules);
    topology_ = BuildTopology(closed_);
    begin_.assign(closed_.points.size() + 1, 0);
    for (const Edge& e : topology_.edges) {
        ++begin_[U(e.a) + 1];
        ++begin_[U(e.b) + 1];
    }
    std::partial_sum(begin_.begin(), begin_.end(), begin_.begin());
    links_.resize(begin_.back());
    std::vector<std::size_t> fill(begin_.begin(), begin_.end() - 1);
    for (std::size_t i = 0; i < topology_.edges.size(); ++i) {
        const Edge& e = topology_.edges[i];
        links_[fill[U(e.a)]++] = {e.b, static_cast<std::int32_t>(i)};
        links_[fill[U(e.b)]++] = {e.a, static_cast<std::int32_t>(i)};
    }
    Weigh(rules);
    FindBase(rules);
}

bool SeamGraph::inside(std::size_t edge) const {
    const Edge& e = topology_.edges[edge];
    return !e.border() && U(e.face[0]) < real_ && U(e.face[1]) < real_;
}

std::size_t SeamGraph::EdgeOf(std::int32_t a, std::int32_t b) const {
    for (std::size_t p = begin_[U(a)]; p < begin_[U(a) + 1]; ++p) {
        if (links_[p].to == b) return U(links_[p].edge);
    }
    throw UvError("a listed seam is not an edge of its part");
}

void SeamGraph::CloseHoles(const Piece& piece, const SeamRules& rules) {
    closed_ = piece;
    real_ = piece.triangles.size();
    std::vector<std::vector<std::int32_t>> loops = BorderLoops(piece, BuildTopology(piece));
    if (loops.size() < 2) return;
    std::vector<double> length(loops.size(), 0.0);
    for (std::size_t l = 0; l < loops.size(); ++l) {
        for (std::size_t i = 0; i < loops[l].size(); ++i) {
            length[l] += Length(piece.points[U(loops[l][(i + 1) % loops[l].size()])] - piece.points[U(loops[l][i])]);
        }
    }
    std::vector<std::size_t> order(loops.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t x, std::size_t y) { return length[x] > length[y]; });
    const double radius = std::sqrt(TotalArea(piece) / std::numbers::pi);
    for (std::size_t k = 1; k < order.size(); ++k) {
        const std::size_t l = order[k];
        const bool open = rules.open_borders ? static_cast<int>(k) < *rules.open_borders
                                             : length[l] / (2.0 * std::numbers::pi) >= rules.open_width * radius;
        if (open) continue;
        const auto centre = static_cast<std::int32_t>(closed_.points.size());
        Vec3 sum;
        for (const std::int32_t v : loops[l]) sum = sum + piece.points[U(v)];
        closed_.points.push_back(sum * (1.0 / static_cast<double>(loops[l].size())));
        for (std::size_t i = 0; i < loops[l].size(); ++i) {
            closed_.triangles.push_back({loops[l][(i + 1) % loops[l].size()], loops[l][i], centre});
        }
    }
}

void SeamGraph::Weigh(const SeamRules& rules) {
    const std::size_t count = topology_.edges.size();
    length_.resize(count);
    cost_.resize(count);
    extra_cost_.resize(count);
    std::vector<Vec3> normal(closed_.triangles.size()), centre(closed_.triangles.size());
    for (std::size_t f = 0; f < normal.size(); ++f) {
        normal[f] = Normal(closed_, f);
        const Tri& t = closed_.triangles[f];
        centre[f] = (closed_.points[U(t[0])] + closed_.points[U(t[1])] + closed_.points[U(t[2])]) * (1.0 / 3.0);
    }
    const auto visible = [&](std::int32_t f) { return U(f) < real_ ? rules.visible[U(f)] : 1.0; };
    for (std::size_t i = 0; i < count; ++i) {
        const Edge& e = topology_.edges[i];
        length_[i] = Length(closed_.points[U(e.a)] - closed_.points[U(e.b)]);
        cost_[i] = extra_cost_[i] = length_[i];
        if (e.border()) continue;
        if ((U(e.face[0]) < real_) != (U(e.face[1]) < real_)) {
            cost_[i] *= kRim;
            extra_cost_[i] *= kRim;
            continue;
        }
        const Vec3 &n = normal[U(e.face[0])], &m = normal[U(e.face[1])];
        double groove = 0.0;  // degrees, of a concave edge
        if (Dot(centre[U(e.face[1])] - centre[U(e.face[0])], n) > 0.0) {
            groove = std::acos(std::clamp(Dot(n, m), -1.0, 1.0)) * 180.0 / std::numbers::pi;
        }
        const double seen = std::max(visible(e.face[0]), visible(e.face[1]));
        const double open = std::exp(-groove / 18.0);
        cost_[i] *= (0.04 + 3.0 * seen) * (0.15 + 0.85 * open);
        extra_cost_[i] *= (0.35 + seen) * (0.25 + 0.75 * open);
    }
    for (const auto& [a, b] : rules.not_seams) {
        const std::size_t i = EdgeOf(a, b);
        cost_[i] *= kNever;
        extra_cost_[i] *= kNever;
    }
    for (const auto& [a, b] : rules.seams) {
        const std::size_t i = EdgeOf(a, b);
        cost_[i] *= 1e-6;
        extra_cost_[i] *= 1e-6;
    }
}

SeamGraph::Paths SeamGraph::Shortest(const std::vector<double>& weight, const std::vector<std::int32_t>& from,
                                     double limit) const {
    Paths out{std::vector<double>(closed_.points.size(), kFar), std::vector<std::int32_t>(closed_.points.size(), -1)};
    using Item = std::pair<double, std::int32_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> queue;
    for (const std::int32_t v : from) {
        out.distance[U(v)] = 0.0;
        queue.push({0.0, v});
    }
    while (!queue.empty()) {
        const auto [d, v] = queue.top();
        queue.pop();
        if (d > out.distance[U(v)]) continue;
        for (std::size_t p = begin_[U(v)]; p < begin_[U(v) + 1]; ++p) {
            const double next = d + weight[U(links_[p].edge)];
            if (next >= out.distance[U(links_[p].to)] || (limit >= 0.0 && next > limit)) continue;
            out.distance[U(links_[p].to)] = next;
            out.previous[U(links_[p].to)] = links_[p].edge;
            queue.push({next, links_[p].to});
        }
    }
    return out;
}

std::vector<std::int32_t> SeamGraph::Rim(const std::vector<char>* cut) const {
    std::vector<char> on(closed_.points.size(), 0);
    for (std::size_t i = 0; i < topology_.edges.size(); ++i) {
        const Edge& e = topology_.edges[i];
        if (e.border() || (cut != nullptr && (*cut)[i])) on[U(e.a)] = on[U(e.b)] = 1;
    }
    std::vector<std::int32_t> out;
    for (std::size_t v = 0; v < on.size(); ++v) {
        if (on[v]) out.push_back(static_cast<std::int32_t>(v));
    }
    return out;
}

void SeamGraph::Trace(const Paths& paths, std::int32_t vertex, std::vector<char>& cut) const {
    while (paths.previous[U(vertex)] >= 0) {
        const std::size_t i = U(paths.previous[U(vertex)]);
        cut[i] = 1;
        const Edge& e = topology_.edges[i];
        vertex = e.a == vertex ? e.b : e.a;
    }
}

bool SeamGraph::Whole(const std::vector<char>& cut) const {
    std::vector<std::int32_t> parent(real_);
    std::iota(parent.begin(), parent.end(), 0);
    std::size_t pieces = real_;
    for (std::size_t i = 0; i < topology_.edges.size(); ++i) {
        if (cut[i] || !inside(i)) continue;
        const Edge& e = topology_.edges[i];
        const std::int32_t f = Find(parent, e.face[0]), g = Find(parent, e.face[1]);
        if (f == g) continue;
        parent[U(f)] = g;
        --pieces;
    }
    return pieces == 1;
}

void SeamGraph::FindBase(const SeamRules& rules) {
    const std::vector<Edge>& edges = topology_.edges;
    base_.assign(edges.size(), 0);
    std::vector<std::int32_t> rim = Rim(nullptr);
    const bool closed = rim.empty();
    if (closed) {  // the most hidden vertex stands for the border
        std::vector<double> seen(closed_.points.size(), 0.0);
        for (std::size_t f = 0; f < real_; ++f) {
            for (const std::int32_t v : closed_.triangles[f]) seen[U(v)] = std::max(seen[U(v)], rules.visible[f]);
        }
        rim.push_back(static_cast<std::int32_t>(std::min_element(seen.begin(), seen.end()) - seen.begin()));
    }
    const Paths paths = Shortest(cost_, rim);
    std::vector<char> tree(edges.size(), 0);
    for (const std::int32_t e : paths.previous) {
        if (e >= 0) tree[U(e)] = 1;
    }
    std::vector<std::size_t> free;
    for (std::size_t i = 0; i < edges.size(); ++i) {
        if (!edges[i].border() && !tree[i]) free.push_back(i);
    }
    const auto loop = [&](std::size_t i) {
        return paths.distance[U(edges[i].a)] + paths.distance[U(edges[i].b)] + cost_[i];
    };
    std::stable_sort(free.begin(), free.end(), [&](std::size_t x, std::size_t y) { return loop(x) > loop(y); });
    std::vector<std::int32_t> parent(closed_.triangles.size());
    std::iota(parent.begin(), parent.end(), 0);
    bool any = false;
    for (const std::size_t i : free) {
        const std::int32_t f = Find(parent, edges[i].face[0]);
        const std::int32_t g = Find(parent, edges[i].face[1]);
        if (f != g) {
            parent[U(f)] = g;
            continue;
        }
        any = true;
        base_[i] = 1;
        Trace(paths, edges[i].a, base_);
        Trace(paths, edges[i].b, base_);
    }
    if (!any) {
        const Paths metric = Shortest(length_, rim);
        const auto tip = static_cast<std::int32_t>(
            std::max_element(metric.distance.begin(), metric.distance.end()) - metric.distance.begin());
        if (closed || metric.distance[U(tip)] * metric.distance[U(tip)] > kCone * TotalArea(closed_)) {
            Trace(paths, tip, base_);
        }
    }
    // Listed seams, each group linked to the rest of the cut by its cheapest path.
    for (const auto& [a, b] : rules.seams) {
        const std::size_t edge = EdgeOf(a, b);
        if (base_[edge]) continue;
        const Paths link = Shortest(cost_, Rim(&base_));
        base_[edge] = 1;
        Trace(link, link.distance[U(a)] <= link.distance[U(b)] ? a : b, base_);
    }
    if (!Whole(base_)) throw UvError("the listed seams cut the part in two");
    for (const auto& [a, b] : rules.not_seams) {
        if (base_[EdgeOf(a, b)]) throw UvError("the part cannot be opened without cutting an edge listed in not_seams");
    }
}

std::vector<std::vector<char>> SeamGraph::ExtraCuts(const std::vector<char>& cut, const std::vector<double>& stretch,
                                                    std::size_t most) const {
    const std::size_t count = closed_.points.size();
    std::vector<double> area(count, 0.0), sum(count, 0.0);
    double total = 0.0;
    for (std::size_t f = 0; f < closed_.triangles.size(); ++f) {
        const double a = Area(closed_, f);
        total += a;
        for (const std::int32_t v : closed_.triangles[f]) {
            area[U(v)] += a;
            if (f < real_) sum[U(v)] += a * stretch[f];
        }
    }
    const double radius = 0.12 * std::sqrt(total);
    const std::vector<std::int32_t> rim = Rim(&cut);
    const Paths paths = Shortest(extra_cost_, rim);
    const Paths metric = Shortest(length_, rim);
    std::vector<std::int32_t> places;
    for (const double away : {0.25 * radius, 0.0}) {
        for (std::size_t v = 0; v < count; ++v) {
            if (metric.distance[v] > away && metric.distance[v] < kFar && area[v] > 0.0) {
                places.push_back(static_cast<std::int32_t>(v));
            }
        }
        if (!places.empty()) break;
    }
    std::stable_sort(places.begin(), places.end(), [&](std::int32_t x, std::int32_t y) {
        return sum[U(x)] / area[U(x)] > sum[U(y)] / area[U(y)];
    });
    if (places.size() > 60) places.resize(60);
    std::vector<double> score(places.size(), 0.0);  // the mean stretch around each place
    ParallelFor(places.size(), 4, [&](std::size_t i) {
        const Paths near = Shortest(length_, {places[i]}, radius);
        double a = 0.0, s = 0.0;
        for (std::size_t v = 0; v < count; ++v) {
            if (near.distance[v] < kFar) {
                a += area[v];
                s += sum[v];
            }
        }
        score[i] = s / a;
    });
    std::vector<std::size_t> order(places.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t x, std::size_t y) { return score[x] > score[y]; });
    std::vector<std::vector<char>> out;
    std::vector<std::int32_t> done;
    for (const std::size_t i : order) {
        if (out.size() == most) break;
        const std::int32_t v = places[i];
        const bool close = std::any_of(done.begin(), done.end(), [&](std::int32_t u) {
            return Length(closed_.points[U(u)] - closed_.points[U(v)]) < radius;
        });
        if (close || paths.distance[U(v)] >= kNever * 1e-3 * radius) continue;
        done.push_back(v);
        out.push_back(cut);
        Trace(paths, v, out.back());
        if (!Whole(out.back())) out.pop_back();
    }
    return out;
}

}  // namespace uzp::uv
