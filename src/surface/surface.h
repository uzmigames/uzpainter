#pragma once

// The surface of a mesh file for the tools that work on it texel by texel (`SURFACE.md`): the
// triangles in the file's scene, in centimetres, and which of them each texel of a sheet shows.

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "mesh/texturing_mesh.h"
#include "uv/piece.h"

namespace uzp::surface {

using uv::Tri;
using uv::Vec3;

/// A file, a recipe or an argument the tools refuse; nothing is written.
class SurfaceError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct Surface {
    std::vector<Vec3> points;                          ///< equal places are one point
    std::vector<Tri> triangles;                        ///< all of them, in file order
    std::vector<std::array<mesh::Float2, 3>> uv;       ///< per triangle
    std::vector<std::array<Vec3, 3>> normals;          ///< unit; the face's where the file has none
    std::vector<std::array<Vec3, 3>> tangents;         ///< MikkTSpace, unit
    std::vector<double> bitangent_sign;                ///< per triangle
    std::vector<std::int32_t> object, material;        ///< per triangle
    std::vector<std::string> objects, materials;

    [[nodiscard]] std::array<Vec3, 3> Corners(std::size_t triangle) const;
};

/// `mesh` with its transforms applied. `unit_cm`: centimetres per unit of the file, instead of the
/// unit it states (an OBJ states none and is taken as centimetres).
Surface SurfaceOf(mesh::TexturingMesh mesh, std::optional<double> unit_cm);

/// An FBX, glTF or OBJ file as it is stored: positions in the file's unit, no tangents. Throws `SurfaceError` for
/// another format.
mesh::TexturingMesh ReadMesh(const std::filesystem::path& path);

/// `SurfaceOf` a file that `ReadMesh` reads.
Surface ReadSurface(const std::filesystem::path& path, std::optional<double> unit_cm);

/// The points and triangles of a mesh alone, in centimetres: equal places are one point.
struct Shell {
    std::vector<Vec3> points;
    std::vector<Tri> triangles;  ///< counter-clockwise from outside
};
/// The same files as `ReadSurface`, with UVs or without.
Shell ReadShell(const std::filesystem::path& path, std::optional<double> unit_cm);

/// The index of the material called `name`; without a name, the only one. Throws `SurfaceError`
/// listing the materials.
std::int32_t MaterialIndex(const Surface& surface, const std::optional<std::string>& name);

/// The weights of the corners at a point of the sheet, `x` and `y` in its sides from the top left:
/// one is below zero outside the triangle.
std::array<double, 3> WeightsAt(const std::array<mesh::Float2, 3>& uv, double x, double y);

/// The texels of a square sheet, rows top first (v = 1), each with the triangle on its centre.
struct Texels {
    std::uint32_t size = 0;
    std::vector<std::int32_t> triangle;  ///< -1: none
    std::vector<std::uint32_t> covered;  ///< the texels that have one, in order

    /// The weights of the triangle's corners at the centre of `texel`.
    [[nodiscard]] std::array<double, 3> Weights(const Surface& surface, std::uint32_t texel) const;

    struct Place {
        std::size_t triangle = 0;
        std::array<double, 3> weights{};
    };
    /// What is at (dx, dy) texels from the centre of `texel`, of the triangles that it and the texels
    /// around it show; nothing beyond the island.
    [[nodiscard]] std::optional<Place> At(const Surface& surface, std::uint32_t texel, double dx, double dy) const;
};

/// The first triangle on a texel has it; `shared`, when given, is told of each `other` that covers it too.
Texels Rasterize(const Surface& surface, std::int32_t material, std::uint32_t size,
                 const std::function<void(std::uint32_t texel, std::int32_t owner, std::int32_t other)>& shared = {});

/// Per texel, the covered one nearest to it within `reach` texels: itself when it is covered,
/// `kNoTexel` when there is none.
inline constexpr std::uint32_t kNoTexel = 0xffffffffu;
std::vector<std::uint32_t> NearestTexels(const Texels& texels, std::uint32_t reach);

inline Vec3 Blend(const std::array<Vec3, 3>& v, const std::array<double, 3>& w) {
    return v[0] * w[0] + v[1] * w[1] + v[2] * w[2];
}
inline Vec3 Unit(Vec3 v) {
    const double length = uv::Length(v);
    return length > 0.0 ? v * (1.0 / length) : v;
}

/// Runs `body(first, last)` over [0, count) in ranges, on every thread of the machine.
void ForRanges(std::size_t count, const std::function<void(std::size_t, std::size_t)>& body);

}  // namespace uzp::surface
