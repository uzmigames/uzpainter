#include "uv/flatten.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <unordered_map>

#include "uv/sparse_solver.h"

namespace uzp::uv {

namespace {

using Pair = std::pair<std::int32_t, std::int32_t>;

/// How near the border may come to itself for free, in border edges: far at first, which keeps the
/// steps long, then the reach that stays.
constexpr std::array<double, 4> kReaches{2.0, 1.0, 0.5, 0.25};
constexpr double kRough = 1e-3;    // the settling of every reach but the last
constexpr double kBarrier = 0.02;  // the barrier's weight, in squared border edges

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }

std::vector<Pair> EdgePairs(const Topology& topology) {
    std::vector<Pair> out;
    out.reserve(topology.edges.size());
    for (const Edge& e : topology.edges) out.emplace_back(e.a, e.b);
    return out;
}

/// The border on a circle, each inner vertex at the mean of its neighbours.
std::vector<Vec2> Start(const Piece& piece, const Topology& topology) {
    const std::vector<std::vector<std::int32_t>> loops = BorderLoops(piece, topology);
    const auto euler = static_cast<std::ptrdiff_t>(piece.points.size() + piece.triangles.size()) -
                       static_cast<std::ptrdiff_t>(topology.edges.size());
    if (loops.size() != 1 || euler != 1) throw UvError("the cut does not open the part to a disk");
    const std::vector<std::int32_t>& loop = loops[0];
    std::vector<double> at(loop.size() + 1, 0.0);
    for (std::size_t i = 0; i < loop.size(); ++i) {
        at[i + 1] = at[i] + Length(piece.points[U(loop[(i + 1) % loop.size()])] - piece.points[U(loop[i])]);
    }
    std::vector<Vec2> uv(piece.points.size());
    std::vector<char> fixed(piece.points.size(), 0);
    for (std::size_t i = 0; i < loop.size(); ++i) {
        const double angle = 2.0 * std::numbers::pi * at[i] / at.back();
        uv[U(loop[i])] = {std::cos(angle), std::sin(angle)};
        fixed[U(loop[i])] = 1;
    }
    const std::size_t n = piece.points.size();
    std::vector<Block> diagonal(n, Block{}), off(topology.edges.size(), Block{});
    std::vector<Vec2> right(n);
    for (std::size_t i = 0; i < topology.edges.size(); ++i) {
        const Edge& e = topology.edges[i];
        for (const auto& [v, w] : {Pair{e.a, e.b}, Pair{e.b, e.a}}) {
            if (fixed[U(v)]) continue;
            diagonal[U(v)][0] += 1.0;
            diagonal[U(v)][3] += 1.0;
            if (fixed[U(w)]) right[U(v)] = right[U(v)] + uv[U(w)];
        }
        if (!fixed[U(e.a)] && !fixed[U(e.b)]) off[i] = {-1.0, 0.0, 0.0, -1.0};
    }
    for (std::size_t v = 0; v < n; ++v) {
        if (fixed[v]) {
            diagonal[v] = {1.0, 0.0, 0.0, 1.0};
            right[v] = uv[v];
        }
    }
    const std::vector<Pair> pairs = EdgePairs(topology);
    BlockCholesky solver;
    solver.Analyze(n, pairs, DissectionOrder(piece.points, pairs));
    if (!solver.Factor(diagonal, off)) throw UvError("the start of the unwrap has no solution");
    solver.Solve(right);
    return right;
}

/// F = U diag(major, minor) Vᵀ for a matrix of positive determinant, as rotations.
struct Svd {
    double major, minor;
    double cu, su;  // U = [[cu, -su], [su, cu]]
    double cv, sv;  // Vᵀ = [[cv, -sv], [sv, cv]]
};

Svd Decompose(const Block& f) {
    const double e = (f[0] + f[3]) / 2.0, d = (f[0] - f[3]) / 2.0;
    const double g = (f[2] + f[1]) / 2.0, h = (f[2] - f[1]) / 2.0;
    const double q = std::hypot(e, h), r = std::hypot(d, g);
    Svd out;
    out.major = q + r;
    out.minor = out.major > 0.0 ? (f[0] * f[3] - f[1] * f[2]) / out.major : 0.0;
    const double a1 = r > 0.0 ? std::atan2(g, d) : 0.0, a2 = std::atan2(h, e);
    const double u = (a2 + a1) / 2.0, v = (a2 - a1) / 2.0;
    out.cu = std::cos(u);
    out.su = std::sin(u);
    out.cv = std::cos(v);
    out.sv = std::sin(v);
    return out;
}

/// U m Vᵀ
Block Turn(const Svd& s, const Block& m) {
    const Block um{s.cu * m[0] - s.su * m[2], s.cu * m[1] - s.su * m[3], s.su * m[0] + s.cu * m[2],
                   s.su * m[1] + s.cu * m[3]};
    return {um[0] * s.cv + um[1] * s.sv, -um[0] * s.sv + um[1] * s.cv, um[2] * s.cv + um[3] * s.sv,
            -um[2] * s.sv + um[3] * s.cv};
}

Vec2 Times(const Block& m, Vec2 v) { return {m[0] * v.x + m[1] * v.y, m[2] * v.x + m[3] * v.y}; }

void AddOuter(Block& m, Vec2 a, Vec2 b, double s) {
    m[0] += s * a.x * b.x;
    m[1] += s * a.x * b.y;
    m[2] += s * a.y * b.x;
    m[3] += s * a.y * b.y;
}

/// The positive zeros of a + b t + c t^2, the smaller first; infinite where there is none.
std::array<double, 2> Zeros(double a, double b, double c) {
    constexpr double kNone = std::numeric_limits<double>::infinity();
    const double d = b * b - 4.0 * a * c;
    if (d < 0.0) return {kNone, kNone};
    const double q = -(b + std::copysign(std::sqrt(d), b)) / 2.0;
    double x = q != 0.0 ? a / q : kNone, y = c != 0.0 ? q / c : kNone;
    if (!(x > 0.0)) x = kNone;
    if (!(y > 0.0)) y = kNone;
    return {std::min(x, y), std::max(x, y)};
}

/// A triangle of the energy: its corners, the gradients of its hat functions at rest, its area and
/// the pairs of its three edges.
struct Element {
    Tri corner;
    std::array<Vec2, 3> g;
    double area = 0.0;
    std::array<std::int32_t, 3> pair;  // corner k to k + 1
    std::array<bool, 3> forward;       // the pair runs from corner k to k + 1
};

struct Contact {
    std::int32_t point, a, b;
    double t, distance, reach;
    Vec2 normal;  // from the edge to the point
};

class Energy {
public:
    Energy(const Piece& piece, double scale) : topology_(BuildTopology(piece)), edges_(EdgePairs(topology_)) {
        elements_.resize(piece.triangles.size());
        for (std::size_t f = 0; f < elements_.size(); ++f) {
            Element& e = elements_[f];
            e.corner = piece.triangles[f];
            const Vec3 &p = piece.points[U(e.corner[0])], x = piece.points[U(e.corner[1])] - p,
                       y = piece.points[U(e.corner[2])] - p;
            const double length = Length(x) * scale;
            const double along = Dot(x, y) / Length(x) * scale;
            // A sliver counts as a triangle of a hundredth of its base: its rest shape must have an area.
            const double height = std::max(Length(Cross(x, y)) / Length(x) * scale, 0.01 * std::max(length, std::fabs(along)));
            e.g[1] = {1.0 / length, -along / (length * height)};
            e.g[2] = {0.0, 1.0 / height};
            e.g[0] = Vec2{} - e.g[1] - e.g[2];
            e.area = length * height / 2.0;
            for (std::size_t k = 0; k < 3; ++k) {
                e.pair[k] = topology_.face_edges[f][k];
                e.forward[k] = topology_.edges[U(e.pair[k])].a == e.corner[k];
            }
            total_ += e.area;
        }
        spacing_.assign(piece.points.size(), std::numeric_limits<double>::infinity());
        for (std::size_t f = 0; f < elements_.size(); ++f) {
            for (std::size_t k = 0; k < 3; ++k) {
                if (!topology_.edges[U(elements_[f].pair[k])].border()) continue;
                const std::int32_t a = elements_[f].corner[k], b = elements_[f].corner[(k + 1) % 3];
                const double length = Length(piece.points[U(b)] - piece.points[U(a)]) * scale;
                border_.push_back({a, b, length});
                spacing_[U(a)] = std::min(spacing_[U(a)], length);
                spacing_[U(b)] = std::min(spacing_[U(b)], length);
            }
        }
        for (std::size_t v = 0; v < spacing_.size(); ++v) {
            if (spacing_[v] < std::numeric_limits<double>::infinity()) points_.push_back(static_cast<std::int32_t>(v));
        }
        for (std::size_t i = 0; i < edges_.size(); ++i) index_.emplace(Key(edges_[i].first, edges_[i].second), i);
    }

    double total() const { return total_; }
    /// Whether the border may not meet itself (its
    /// barrier's reach, in border edges), or passes through itself (0).
    void Guard(double reach) { guard_ = reach; }

    /// Whether the border crosses or touches itself at `x`.
    bool Crossed(const std::vector<Vec2>& x) {
        bool crossed = false;
        std::vector<std::vector<std::size_t>> from(x.size());
        for (std::size_t e = 0; e < border_.size(); ++e) from[U(border_[e].a)].push_back(e);
        const auto side = [&](std::int32_t a, std::int32_t b, std::int32_t c) {
            return Cross(x[U(b)] - x[U(a)], x[U(c)] - x[U(a)]);
        };
        // Every border edge starts at one vertex: the sweep of a vertex to the end of its edge is the edge.
        std::vector<Vec2> along(x.size());
        for (const Border& e : border_) along[U(e.a)] = (x[U(e.b)] - x[U(e.a)]) * kMargin;
        ForNearby(x, &along, 1.0 / kMargin, kTouch, true, [&](std::int32_t p, const Border& edge) {
            if (crossed) return;
            for (const std::size_t i : from[U(p)]) {
                const std::int32_t q = border_[i].b;
                if (q == edge.a || q == edge.b) continue;
                const double a = side(p, q, edge.a), b = side(p, q, edge.b);
                const double c = side(edge.a, edge.b, p), d = side(edge.a, edge.b, q);
                if (((a >= 0.0) != (b >= 0.0) || a == 0.0 || b == 0.0) && ((c >= 0.0) != (d >= 0.0) || c == 0.0 || d == 0.0)) {
                    crossed = true;
                }
            }
        });
        return crossed;
    }
    const std::vector<Element>& elements() const { return elements_; }

    static Block Deform(const Element& e, const std::vector<Vec2>& x) {
        Block f{};
        for (std::size_t k = 0; k < 3; ++k) AddOuter(f, x[U(e.corner[k])], e.g[k], 1.0);
        return f;
    }

    /// The energy at `x`, infinite when a triangle is turned over.
    double Value(const std::vector<Vec2>& x) {
        double sum = 0.0;
        for (const Element& e : elements_) {
            const Block f = Deform(e, x);
            const double det = f[0] * f[3] - f[1] * f[2];
            if (!(det > 0.0)) return std::numeric_limits<double>::infinity();
            const double norm = f[0] * f[0] + f[1] * f[1] + f[2] * f[2] + f[3] * f[3];
            sum += e.area * norm * (1.0 + 1.0 / (det * det));
        }
        Meet(x);
        for (const Contact& c : contacts_) {
            const double q = c.reach / c.distance - 1.0;
            sum += Weight(c) * q * q;
        }
        return sum;
    }

    /// The Newton direction at `x`, which the last `Value` was of, and the gradient along it (negative).
    double Direction(const std::vector<Vec2>& x, std::vector<Vec2>& step) {
        const std::size_t n = x.size();
        const std::vector<Contact>& contacts = contacts_;
        std::vector<Pair> pairs = edges_;
        std::unordered_map<std::uint64_t, std::size_t> added;
        const auto pair_of = [&](std::int32_t a, std::int32_t b) {
            const std::uint64_t key = Key(a, b);
            if (const auto it = index_.find(key); it != index_.end()) return it->second;
            const auto [it, fresh] = added.emplace(key, pairs.size());
            if (fresh) pairs.emplace_back(std::min(a, b), std::max(a, b));
            return it->second;
        };
        std::vector<std::array<std::size_t, 2>> contact_pairs;
        for (const Contact& c : contacts) contact_pairs.push_back({pair_of(c.point, c.a), pair_of(c.point, c.b)});
        std::vector<Block> diagonal(n, Block{}), off(pairs.size(), Block{});
        std::vector<Vec2> gradient(n);
        for (const Element& e : elements_) {
            const Svd s = Decompose(Deform(e, x));
            const double a = s.major, b = s.minor;
            const double pa = 2.0 * (a - 1.0 / (a * a * a)), pb = 2.0 * (b - 1.0 / (b * b * b));
            const Block p = Turn(s, {pa, 0.0, 0.0, pb});
            for (std::size_t k = 0; k < 3; ++k) gradient[U(e.corner[k])] = gradient[U(e.corner[k])] + Times(p, e.g[k]) * e.area;
            const double cube = a * a * a * b * b * b;
            const double r = std::numbers::sqrt2 / 2.0;
            const std::array<std::pair<double, Block>, 4> modes{{
                {2.0 + 6.0 / (a * a * a * a), {1.0, 0.0, 0.0, 0.0}},
                {2.0 + 6.0 / (b * b * b * b), {0.0, 0.0, 0.0, 1.0}},
                {2.0 - 2.0 * (a * a - a * b + b * b) / cube, {0.0, -r, r, 0.0}},
                {2.0 + 2.0 * (a * a + a * b + b * b) / cube, {0.0, r, r, 0.0}},
            }};
            for (const auto& [value, shape] : modes) {
                if (!(value > 0.0)) continue;
                const Block q = Turn(s, shape);
                const std::array<Vec2, 3> v{Times(q, e.g[0]), Times(q, e.g[1]), Times(q, e.g[2])};
                const double w = value * e.area;
                for (std::size_t k = 0; k < 3; ++k) {
                    const std::size_t l = (k + 1) % 3;
                    AddOuter(diagonal[U(e.corner[k])], v[k], v[k], w);
                    if (e.forward[k]) {
                        AddOuter(off[U(e.pair[k])], v[k], v[l], w);
                    } else {
                        AddOuter(off[U(e.pair[k])], v[l], v[k], w);
                    }
                }
            }
        }
        for (std::size_t i = 0; i < contacts.size(); ++i) {
            const Contact& c = contacts[i];
            const double q = c.reach / c.distance - 1.0, d = c.distance, w = Weight(c);
            const double first = -2.0 * w * q * c.reach / (d * d);
            const double second = 2.0 * w * (c.reach * c.reach / (d * d * d * d) + 2.0 * q * c.reach / (d * d * d));
            const std::array<std::int32_t, 3> v{c.point, c.a, c.b};
            const std::array<double, 3> s{1.0, c.t - 1.0, -c.t};
            for (std::size_t k = 0; k < 3; ++k) {
                gradient[U(v[k])] = gradient[U(v[k])] + c.normal * (first * s[k]);
                AddOuter(diagonal[U(v[k])], c.normal, c.normal, second * s[k] * s[k]);
            }
            AddOuter(off[contact_pairs[i][0]], c.normal, c.normal, second * s[0] * s[1]);
            AddOuter(off[contact_pairs[i][1]], c.normal, c.normal, second * s[0] * s[2]);
            AddOuter(off[index_.at(Key(c.a, c.b))], c.normal, c.normal, second * s[1] * s[2]);
        }
        double mean = 0.0;
        for (const Block& d : diagonal) mean += d[0] + d[3];
        mean /= 2.0 * static_cast<double>(n);
        std::vector<Vec3> flat(n);
        for (std::size_t v = 0; v < n; ++v) flat[v] = {x[v].x, x[v].y, 0.0};
        BlockCholesky solver;
        solver.Analyze(n, pairs, DissectionOrder(flat, pairs));
        for (double shift = 1e-9; shift < 1.0; shift *= 100.0) {
            std::vector<Block> shifted = diagonal;
            for (Block& d : shifted) {
                d[0] += shift * mean + 1e-9 * d[0];
                d[3] += shift * mean + 1e-9 * d[3];
            }
            if (!solver.Factor(shifted, off)) continue;
            step.assign(n, Vec2{});
            for (std::size_t v = 0; v < n; ++v) step[v] = gradient[v] * -1.0;
            solver.Solve(step);
            double slope = 0.0;
            for (std::size_t v = 0; v < n; ++v) slope += Dot(step[v], gradient[v]);
            if (slope < 0.0) return slope;
        }
        return 0.0;
    }

    /// The longest step along `step`, at most 1, that turns no triangle over and brings no border
    /// vertex to a border edge, with a margin.
    double LongestStep(const std::vector<Vec2>& x, const std::vector<Vec2>& step) {
        double most = 1.0 / kMargin;
        for (const Element& e : elements_) {
            const Vec2 a = x[U(e.corner[1])] - x[U(e.corner[0])], b = x[U(e.corner[2])] - x[U(e.corner[0])];
            const Vec2 da = step[U(e.corner[1])] - step[U(e.corner[0])], db = step[U(e.corner[2])] - step[U(e.corner[0])];
            most = std::min(most, Zeros(Cross(a, b), Cross(a, db) + Cross(da, b), Cross(da, db))[0]);
        }
        if (guard_ == 0.0) return std::min(1.0, most * kMargin);
        ForNearby(x, &step, most, kTouch, false, [&](std::int32_t p, const Border& edge) {
            const Vec2 a = x[U(edge.a)] - x[U(p)], b = x[U(edge.b)] - x[U(p)];
            const Vec2 da = step[U(edge.a)] - step[U(p)], db = step[U(edge.b)] - step[U(p)];
            double c0 = Cross(a, b), c1 = Cross(a, db) + Cross(da, b), c2 = Cross(da, db);
            if (c0 < 0.0) {
                c0 = -c0;
                c1 = -c1;
                c2 = -c2;
            }
            // On the edge's line, but not always on the edge: the second time may be the one that is.
            for (const double t : Zeros(c0, c1, c2)) {
                if (!(t < most)) return;
                const Vec2 at = a + da * t, to = b + db * t, along = to - at;
                const double s = -Dot(at, along) / std::max(Dot(along, along), 1e-300);
                if (s > -1e-6 && s < 1.0 + 1e-6) {
                    most = t;
                    return;
                }
            }
        });
        return std::min(1.0, most * kMargin);
    }

private:
    static constexpr double kMargin = 0.9;

    struct Border {
        std::int32_t a, b;
        double length;
    };

    static constexpr auto kTouch = [](const Border&) { return 0.0; };  // only what meets

    static std::uint64_t Key(std::int32_t a, std::int32_t b) {
        return static_cast<std::uint64_t>(std::min(a, b)) << 32 | static_cast<std::uint64_t>(std::max(a, b));
    }

    double Weight(const Contact& c) const {
        const double edge = c.reach / guard_;
        return kBarrier * edge * edge;
    }

    /// Finds the contacts of the border at `x`.
    void Meet(const std::vector<Vec2>& x) {
        contacts_.clear();
        if (guard_ == 0.0) return;
        // No vertex counts further from an edge than its own reach; the last digits are for the rounding.
        const auto most = [&](const Border& edge) { return guard_ * edge.length * (1.0 + 1e-9); };
        ForNearby(x, nullptr, 0.0, most, false, [&](std::int32_t p, const Border& edge) {
            const double reach = guard_ * std::min(edge.length, spacing_[U(p)]);
            const Vec2 a = x[U(edge.a)], along = x[U(edge.b)] - a, to = x[U(p)] - a;
            const double t = std::clamp(Dot(to, along) / std::max(Dot(along, along), 1e-300), 0.0, 1.0);
            const Vec2 gap = to - along * t;
            const double d = Length(gap);
            if (d < reach && d > 0.0) contacts_.push_back({p, edge.a, edge.b, t, d, reach, gap * (1.0 / d)});
        });
    }

    /// Calls `body` for the border vertices and edges whose boxes, swept along `step` up to `most`
    /// and grown by the edge's `reach`, meet (`still`: only the vertices sweep). An edge is never paired
    /// with its own ends.
    template <typename Reach, typename Body>
    void ForNearby(const std::vector<Vec2>& x, const std::vector<Vec2>* step, double most, Reach grown, bool still,
                   Body body) {
        const double far = std::min(most, 1.0 / kMargin);
        const auto low = [&](std::int32_t v) {
            const Vec2 p = x[U(v)], q = step ? p + (*step)[U(v)] * far : p;
            return Vec2{std::min(p.x, q.x), std::min(p.y, q.y)};
        };
        const auto high = [&](std::int32_t v) {
            const Vec2 p = x[U(v)], q = step ? p + (*step)[U(v)] * far : p;
            return Vec2{std::max(p.x, q.x), std::max(p.y, q.y)};
        };
        Vec2 least = low(points_[0]), top = high(points_[0]);
        for (const std::int32_t v : points_) {
            const Vec2 l = low(v), h = high(v);
            least = {std::min(least.x, l.x), std::min(least.y, l.y)};
            top = {std::max(top.x, h.x), std::max(top.y, h.y)};
        }
        const int side = std::clamp(static_cast<int>(std::sqrt(static_cast<double>(points_.size())) * 2.0), 4, 256);
        const double cx = side / std::max(top.x - least.x, 1e-300), cy = side / std::max(top.y - least.y, 1e-300);
        const auto cell = [&](double v, double origin, double per) {
            return std::clamp(static_cast<int>((v - origin) * per), 0, side - 1);
        };
        const auto cells = [&](Vec2 l, Vec2 h, const auto& visit) {
            const int x1 = cell(h.x, least.x, cx), y1 = cell(h.y, least.y, cy);
            for (int j = cell(l.y, least.y, cy); j <= y1; ++j) {
                for (int i = cell(l.x, least.x, cx); i <= x1; ++i) visit(static_cast<std::size_t>(j * side + i));
            }
        };
        const auto box = [&](const Border& e) {
            const Vec2 al = still ? x[U(e.a)] : low(e.a), bl = still ? x[U(e.b)] : low(e.b);
            const Vec2 ah = still ? x[U(e.a)] : high(e.a), bh = still ? x[U(e.b)] : high(e.b);
            const double reach = grown(e);
            return std::pair{Vec2{std::min(al.x, bl.x) - reach, std::min(al.y, bl.y) - reach},
                             Vec2{std::max(ah.x, bh.x) + reach, std::max(ah.y, bh.y) + reach}};
        };
        grid_begin_.assign(static_cast<std::size_t>(side * side) + 1, 0);
        std::vector<std::pair<Vec2, Vec2>> boxes(border_.size());
        for (std::size_t e = 0; e < border_.size(); ++e) {
            boxes[e] = box(border_[e]);
            cells(boxes[e].first, boxes[e].second, [&](std::size_t c) { ++grid_begin_[c + 1]; });
        }
        std::partial_sum(grid_begin_.begin(), grid_begin_.end(), grid_begin_.begin());
        grid_.resize(grid_begin_.back());
        std::vector<std::size_t> fill(grid_begin_.begin(), grid_begin_.end() - 1);
        for (std::size_t e = 0; e < border_.size(); ++e) {
            cells(boxes[e].first, boxes[e].second, [&](std::size_t c) { grid_[fill[c]++] = static_cast<std::int32_t>(e); });
        }
        seen_.assign(border_.size(), -1);
        for (const std::int32_t p : points_) {
            const Vec2 l = low(p), h = high(p);
            cells(l, h, [&](std::size_t c) {
                for (std::size_t i = grid_begin_[c]; i < grid_begin_[c + 1]; ++i) {
                    const std::size_t e = U(grid_[i]);
                    if (seen_[e] == p) continue;
                    seen_[e] = p;
                    const Border& edge = border_[e];
                    if (edge.a == p || edge.b == p) continue;
                    const auto& [bl, bh] = boxes[e];
                    if (h.x < bl.x || l.x > bh.x || h.y < bl.y || l.y > bh.y) continue;
                    body(p, edge);
                }
            });
        }
    }

    Topology topology_;
    std::vector<Pair> edges_;
    std::unordered_map<std::uint64_t, std::size_t> index_;
    std::vector<Element> elements_;
    std::vector<Border> border_;
    std::vector<double> spacing_;        // per vertex, its shortest border edge at rest
    std::vector<std::int32_t> points_;   // the border's vertices
    std::vector<std::size_t> grid_begin_;
    std::vector<std::int32_t> grid_, seen_;
    std::vector<Contact> contacts_;  // where the last `Value` was
    double total_ = 0.0;
    double guard_ = 0.0;
};

/// Newton steps from `x` until the energy settles.
void Settle(Energy& energy, std::vector<Vec2>& x, const FlattenOptions& options, int& iterations) {
    double value = energy.Value(x);
    if (!(value < std::numeric_limits<double>::infinity())) throw UvError("the start of the unwrap turns a triangle over");
    std::vector<Vec2> step, next(x.size());
    for (int i = 0, quiet = 0; i < options.iterations && quiet < 2; ++i, ++iterations) {
        const double slope = energy.Direction(x, step);
        if (!(slope < 0.0)) return;
        double length = energy.LongestStep(x, step);
        double reached = value;
        bool moved = false;
        for (int tries = 0; tries < 40 && !moved; ++tries, length *= 0.5) {
            for (std::size_t v = 0; v < x.size(); ++v) next[v] = x[v] + step[v] * length;
            reached = energy.Value(next);
            moved = reached <= value + 1e-4 * length * slope;
        }
        if (!moved) return;
        x.swap(next);
        quiet = value - reached < options.settle * value ? quiet + 1 : 0;
        value = reached;
    }
}

}  // namespace

double WeightedQuantile(const std::vector<double>& values, const std::vector<double>& weights, double at) {
    std::vector<std::size_t> order(values.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::sort(order.begin(), order.end(), [&](std::size_t x, std::size_t y) { return values[x] < values[y]; });
    const double total = std::accumulate(weights.begin(), weights.end(), 0.0);
    double sum = 0.0;
    for (const std::size_t i : order) {
        sum += weights[i];
        if (sum >= at * total) return values[i];
    }
    return order.empty() ? 0.0 : values[order.back()];
}

Flat Flatten(const Piece& opened, std::size_t real, const FlattenOptions& options) {
    const std::vector<Vec2> start = Start(opened, BuildTopology(opened));
    Flat out;
    std::vector<std::int32_t> id(opened.points.size(), -1);
    std::vector<Vec2> x;
    for (std::size_t f = 0; f < real; ++f) {
        Tri t = opened.triangles[f];
        for (std::int32_t& v : t) {
            if (id[U(v)] < 0) {
                id[U(v)] = static_cast<std::int32_t>(x.size());
                x.push_back(start[U(v)]);
                out.piece.points.push_back(opened.points[U(v)]);
            }
            v = id[U(v)];
        }
        out.piece.triangles.push_back(t);
    }
    const double scale = std::sqrt(std::numbers::pi / TotalArea(out.piece));
    Energy energy(out.piece, scale);
    const std::vector<Vec2> first = x;
    Settle(energy, x, options, out.iterations);
    if (energy.Crossed(x)) {  // again, with a border that may not meet itself
        x = first;
        for (const double reach : kReaches) {
            energy.Guard(reach);
            FlattenOptions stage = options;
            if (reach != kReaches.back()) stage.settle = std::max(kRough, options.settle);
            Settle(energy, x, stage, out.iterations);
        }
        out.guarded = true;
    }
    std::vector<double> ratio, weight;
    double sum = 0.0;
    for (const Element& e : energy.elements()) {
        const Svd s = Decompose(Energy::Deform(e, x));
        out.stretch.push_back({s.major, s.minor});
        ratio.push_back(s.major / s.minor);
        weight.push_back(e.area);
        sum += e.area * (s.major * s.major + s.minor * s.minor + 1.0 / (s.major * s.major) + 1.0 / (s.minor * s.minor));
    }
    out.p90 = WeightedQuantile(ratio, weight, 0.9);
    out.energy = sum / energy.total();
    out.uv = std::move(x);
    for (Vec2& p : out.uv) p = p * (1.0 / scale);
    return out;
}

}  // namespace uzp::uv
