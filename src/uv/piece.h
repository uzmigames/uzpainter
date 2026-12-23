#pragma once

// The unwrap's working mesh (`UV.md`): a piece is the triangles of one connected part, with its own
// vertex numbering, and its edges.

#include <array>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <vector>

namespace uzp::uv {

/// A mesh or a part file the unwrap refuses; nothing is written.
class UvError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct Vec2 {
    double x = 0.0;
    double y = 0.0;
};
struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

inline Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
inline Vec2 operator*(Vec2 a, double s) { return {a.x * s, a.y * s}; }
inline double Dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
inline double Cross(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
double Length(Vec2 a);

inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double Length(Vec3 a);

using Tri = std::array<std::int32_t, 3>;

struct Piece {
    std::vector<Vec3> points;
    std::vector<Tri> triangles;
};

/// An edge between vertices a < b and the one or two triangles on it (-1: none).
struct Edge {
    std::int32_t a = 0;
    std::int32_t b = 0;
    std::array<std::int32_t, 2> face{-1, -1};
    bool border() const { return face[1] < 0; }
};

struct Topology {
    std::vector<Edge> edges;
    /// Per triangle, the edge from corner k to corner k + 1.
    std::vector<std::array<std::int32_t, 3>> face_edges;
};

/// Throws `UvError` for an edge of three or more triangles, two triangles that run along an edge in
/// the same direction, or a triangle that repeats a vertex.
Topology BuildTopology(const Piece& piece);

/// The piece cut along the edges marked in `cut` (by edge index): a vertex is copied for every fan
/// of triangles the cut separates. `source` gives each new vertex its vertex in `piece`.
struct Opened {
    Piece piece;
    std::vector<std::int32_t> source;
};
Opened Open(const Piece& piece, const Topology& topology, const std::vector<char>& cut);

/// The border loops, each a list of vertices in the direction of its triangles. The piece must have
/// no vertex shared by two fans (`Open` makes sure).
std::vector<std::vector<std::int32_t>> BorderLoops(const Piece& piece, const Topology& topology);

/// Triangle area and unit normal (zero for a triangle without area).
double Area(const Piece& piece, std::size_t triangle);
Vec3 Normal(const Piece& piece, std::size_t triangle);
double TotalArea(const Piece& piece);

/// Runs `body(i)` for every i in [0, count) on up to `workers` threads; loops inside loops share the
/// process's `Workers()`. The first exception by index is thrown after all of them end.
void ParallelFor(std::size_t count, unsigned workers, const std::function<void(std::size_t)>& body);

/// Threads for CPU work: the hardware's, or the ones the process was given (uzp_core/types/host_share.h).
unsigned Workers();

}  // namespace uzp::uv
