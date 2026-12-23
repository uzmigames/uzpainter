#include "uv/piece.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <exception>
#include <numeric>
#include <string>
#include <thread>
#include <tuple>

#include "uzp_core/types/host_share.h"

namespace uzp::uv {

namespace {

struct Half {
    std::int32_t a, b, face, corner;
    bool forward;  // the triangle runs from a to b
};

class UnionFind {
public:
    explicit UnionFind(std::size_t n) : parent_(n) { std::iota(parent_.begin(), parent_.end(), 0); }
    std::int32_t Find(std::int32_t i) {
        while (parent_[static_cast<std::size_t>(i)] != i) {
            auto& p = parent_[static_cast<std::size_t>(i)];
            p = parent_[static_cast<std::size_t>(p)];
            i = p;
        }
        return i;
    }
    void Join(std::int32_t a, std::int32_t b) {
        a = Find(a);
        b = Find(b);
        if (a != b) parent_[static_cast<std::size_t>(std::max(a, b))] = std::min(a, b);
    }

private:
    std::vector<std::int32_t> parent_;
};

}  // namespace

double Length(Vec2 a) { return std::sqrt(Dot(a, a)); }
double Length(Vec3 a) { return std::sqrt(Dot(a, a)); }

Topology BuildTopology(const Piece& piece) {
    std::vector<Half> halves;
    halves.reserve(piece.triangles.size() * 3);
    for (std::size_t f = 0; f < piece.triangles.size(); ++f) {
        const Tri& t = piece.triangles[f];
        if (t[0] == t[1] || t[1] == t[2] || t[2] == t[0]) {
            throw UvError("a triangle repeats a vertex");
        }
        for (int k = 0; k < 3; ++k) {
            const std::int32_t u = t[static_cast<std::size_t>(k)];
            const std::int32_t v = t[static_cast<std::size_t>((k + 1) % 3)];
            halves.push_back({std::min(u, v), std::max(u, v), static_cast<std::int32_t>(f), k, u < v});
        }
    }
    std::sort(halves.begin(), halves.end(), [](const Half& x, const Half& y) {
        return std::tie(x.a, x.b, x.face, x.corner) < std::tie(y.a, y.b, y.face, y.corner);
    });
    Topology out;
    out.face_edges.resize(piece.triangles.size());
    for (std::size_t i = 0; i < halves.size();) {
        std::size_t j = i;
        while (j < halves.size() && halves[j].a == halves[i].a && halves[j].b == halves[i].b) ++j;
        if (j - i > 2) throw UvError("an edge belongs to " + std::to_string(j - i) + " triangles");
        if (j - i == 2 && halves[i].forward == halves[i + 1].forward) {
            throw UvError("two neighbouring triangles face opposite ways");
        }
        Edge edge{halves[i].a, halves[i].b, {halves[i].face, j - i == 2 ? halves[i + 1].face : -1}};
        for (std::size_t h = i; h < j; ++h) {
            out.face_edges[static_cast<std::size_t>(halves[h].face)][static_cast<std::size_t>(halves[h].corner)] =
                static_cast<std::int32_t>(out.edges.size());
        }
        out.edges.push_back(edge);
        i = j;
    }
    return out;
}

Opened Open(const Piece& piece, const Topology& topology, const std::vector<char>& cut) {
    UnionFind corners(piece.triangles.size() * 3);
    const auto corner_of = [&](std::int32_t face, std::int32_t vertex) {
        const Tri& t = piece.triangles[static_cast<std::size_t>(face)];
        return face * 3 + (t[0] == vertex ? 0 : t[1] == vertex ? 1 : 2);
    };
    for (std::size_t e = 0; e < topology.edges.size(); ++e) {
        const Edge& edge = topology.edges[e];
        if (edge.border() || cut[e]) continue;
        for (const std::int32_t v : {edge.a, edge.b}) {
            corners.Join(corner_of(edge.face[0], v), corner_of(edge.face[1], v));
        }
    }
    Opened out;
    out.piece.triangles.resize(piece.triangles.size());
    std::vector<std::int32_t> id(piece.triangles.size() * 3, -1);
    for (std::size_t c = 0; c < id.size(); ++c) {
        const auto root = static_cast<std::size_t>(corners.Find(static_cast<std::int32_t>(c)));
        const std::int32_t vertex = piece.triangles[c / 3][c % 3];
        if (id[root] < 0) {
            id[root] = static_cast<std::int32_t>(out.source.size());
            out.source.push_back(vertex);
            out.piece.points.push_back(piece.points[static_cast<std::size_t>(vertex)]);
        }
        out.piece.triangles[c / 3][c % 3] = id[root];
    }
    return out;
}

std::vector<std::vector<std::int32_t>> BorderLoops(const Piece& piece, const Topology& topology) {
    std::vector<std::int32_t> next(piece.points.size(), -1);
    for (std::size_t f = 0; f < piece.triangles.size(); ++f) {
        for (std::size_t k = 0; k < 3; ++k) {
            if (!topology.edges[static_cast<std::size_t>(topology.face_edges[f][k])].border()) continue;
            std::int32_t& slot = next[static_cast<std::size_t>(piece.triangles[f][k])];
            if (slot >= 0) throw UvError("a border touches itself");
            slot = piece.triangles[f][(k + 1) % 3];
        }
    }
    std::vector<std::vector<std::int32_t>> loops;
    for (std::size_t s = 0; s < next.size(); ++s) {
        if (next[s] < 0) continue;
        std::vector<std::int32_t> loop;
        for (auto u = static_cast<std::int32_t>(s); u >= 0 && next[static_cast<std::size_t>(u)] >= 0;) {
            loop.push_back(u);
            const std::int32_t v = next[static_cast<std::size_t>(u)];
            next[static_cast<std::size_t>(u)] = -1;
            u = v;
        }
        loops.push_back(std::move(loop));
    }
    return loops;
}

double Area(const Piece& piece, std::size_t triangle) {
    const Tri& t = piece.triangles[triangle];
    const Vec3& a = piece.points[static_cast<std::size_t>(t[0])];
    return Length(Cross(piece.points[static_cast<std::size_t>(t[1])] - a, piece.points[static_cast<std::size_t>(t[2])] - a)) / 2.0;
}

Vec3 Normal(const Piece& piece, std::size_t triangle) {
    const Tri& t = piece.triangles[triangle];
    const Vec3& a = piece.points[static_cast<std::size_t>(t[0])];
    const Vec3 n = Cross(piece.points[static_cast<std::size_t>(t[1])] - a, piece.points[static_cast<std::size_t>(t[2])] - a);
    const double length = Length(n);
    return length > 0.0 ? n * (1.0 / length) : Vec3{};
}

double TotalArea(const Piece& piece) {
    double sum = 0.0;
    for (std::size_t f = 0; f < piece.triangles.size(); ++f) sum += Area(piece, f);
    return sum;
}

namespace {

/// How many more threads the process may start: a loop inside a loop shares them, so all of them
/// together stay within `Workers`.
std::atomic<int>& Spare() {
    static std::atomic<int> spare{static_cast<int>(Workers()) - 1};
    return spare;
}

}  // namespace

void ParallelFor(std::size_t count, unsigned workers, const std::function<void(std::size_t)>& body) {
    std::vector<std::exception_ptr> errors(count);
    std::atomic<std::size_t> next{0};
    const auto run = [&] {
        for (std::size_t i; (i = next.fetch_add(1)) < count;) {
            try {
                body(i);
            } catch (...) {
                errors[i] = std::current_exception();
            }
        }
    };
    {
        std::vector<std::jthread> threads;
        const std::size_t extra = std::min<std::size_t>(workers > 0 ? workers - 1 : 0, count > 0 ? count - 1 : 0);
        for (std::size_t i = 0; i < extra; ++i) {
            if (Spare().fetch_sub(1) <= 0) {
                Spare().fetch_add(1);
                break;
            }
            threads.emplace_back([&run] {
                run();
                Spare().fetch_add(1);
            });
        }
        run();
    }
    for (const std::exception_ptr& error : errors) {
        if (error) std::rethrow_exception(error);
    }
}

unsigned Workers() { return core::HostThreads(); }

}  // namespace uzp::uv
