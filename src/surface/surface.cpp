#include "surface/surface.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <tuple>
#include <unordered_map>

#include "mesh/fbx_import.h"
#include "mesh/gltf_import.h"
#include "mesh/obj_parser.h"
#include "mesh/tangents.h"
#include "uv/files.h"

namespace uzp::surface {

namespace {

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }
Vec3 Wide(const mesh::Float3& v) { return {v.x, v.y, v.z}; }

/// Centimetres per unit of `mesh`.
double ScaleOf(const mesh::TexturingMesh& mesh, const std::optional<double>& unit_cm) {
    const double metres = mesh.units.source_meters_per_unit;
    return unit_cm.value_or(metres > 0.0 ? metres * 100.0 : 1.0);
}

}  // namespace

mesh::TexturingMesh ReadMesh(const std::filesystem::path& path) {
    std::string extension = uv::Utf8(path.extension());
    std::ranges::transform(extension, extension.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    mesh::TexturingMesh mesh;
    const std::string bytes = uv::ReadFile(path);
    if (extension == ".fbx") {
        mesh::ImportFbx(bytes, mesh);
    } else if (extension == ".glb" || extension == ".gltf") {
        std::vector<mesh::ExternalFile> external;
        mesh::ImportGltf(bytes, [&](const std::string&, const std::filesystem::path& file) { return uv::ReadFile(path.parent_path() / file); },
                         mesh, external);
    } else if (extension == ".obj") {
        mesh::ParseObj(bytes, mesh);
    } else {
        throw SurfaceError("the mesh must be an FBX, glTF or OBJ file");
    }
    return mesh;
}

std::array<Vec3, 3> Surface::Corners(std::size_t triangle) const {
    const Tri& t = triangles[triangle];
    return {points[U(t[0])], points[U(t[1])], points[U(t[2])]};
}

Surface SurfaceOf(mesh::TexturingMesh mesh, std::optional<double> unit_cm) {
    mesh::ComputeTangents(mesh);
    Surface out;
    for (const mesh::Material& material : mesh.materials) out.materials.push_back(material.name);
    const double scale = ScaleOf(mesh, unit_cm);
    std::map<std::tuple<float, float, float>, std::int32_t> places;
    for (const mesh::Object& object : mesh.objects) {
        const auto index = static_cast<std::int32_t>(out.objects.size());
        out.objects.push_back(object.name);
        const mesh::Matrix4& m = object.transform;
        const Vec3 x{m[0], m[1], m[2]}, y{m[4], m[5], m[6]}, z{m[8], m[9], m[10]}, origin{m[12], m[13], m[14]};
        // The cofactor matrix keeps a normal perpendicular under any transform.
        const Vec3 cx = Cross(y, z), cy = Cross(z, x), cz = Cross(x, y);
        const double side = Dot(x, cx) < 0.0 ? -1.0 : 1.0;
        for (const mesh::Triangle& triangle : object.triangles) {
            Tri t{};
            std::array<mesh::Float2, 3> uv{};
            std::array<Vec3, 3> normals{}, tangents{};
            double sign = 0.0;
            for (std::size_t k = 0; k < 3; ++k) {
                const mesh::Corner& corner = mesh.corners[triangle.corners[k]];
                const Vec3 p = Wide(mesh.positions[corner.position]);
                const Vec3 at = (origin + x * p.x + y * p.y + z * p.z) * scale;
                if (!std::isfinite(at.x) || !std::isfinite(at.y) || !std::isfinite(at.z)) throw SurfaceError("a position is not a number");
                const std::tuple key{static_cast<float>(at.x) + 0.0f, static_cast<float>(at.y) + 0.0f, static_cast<float>(at.z) + 0.0f};
                const auto [place, added] = places.try_emplace(key, static_cast<std::int32_t>(out.points.size()));
                if (added) out.points.push_back(at);
                t[k] = place->second;
                uv[k] = corner.uv0;
                normals[k] = Unit((cx * corner.normal.x + cy * corner.normal.y + cz * corner.normal.z) * side);
                tangents[k] = Unit(x * corner.tangent[0] + y * corner.tangent[1] + z * corner.tangent[2]);
                sign += corner.tangent[3];
            }
            const Vec3 a = out.points[U(t[0])], face = Unit(Cross(out.points[U(t[1])] - a, out.points[U(t[2])] - a) * side);
            for (Vec3& n : normals) {
                if (!(Length(n) > 0.0)) n = face;
            }
            out.triangles.push_back(t);
            out.uv.push_back(uv);
            out.normals.push_back(normals);
            out.tangents.push_back(tangents);
            out.bitangent_sign.push_back((sign < 0.0 ? -1.0 : 1.0) * side);
            out.object.push_back(index);
            out.material.push_back(static_cast<std::int32_t>(mesh.corners[triangle.corners[0]].material));
        }
    }
    if (out.triangles.empty()) throw SurfaceError("the mesh has no triangles");
    return out;
}

Surface ReadSurface(const std::filesystem::path& path, std::optional<double> unit_cm) {
    mesh::TexturingMesh mesh = ReadMesh(path);
    if (mesh.flags.corners_without_uv > 0) throw SurfaceError("the mesh has faces without a UV");
    return SurfaceOf(std::move(mesh), unit_cm);
}

Shell ReadShell(const std::filesystem::path& path, std::optional<double> unit_cm) {
    const mesh::TexturingMesh mesh = ReadMesh(path);
    const double scale = ScaleOf(mesh, unit_cm);
    struct Hash {
        std::size_t operator()(const std::array<float, 3>& p) const {
            std::size_t out = 0;
            for (const float v : p) out = (out ^ std::hash<float>{}(v)) * 0x9e3779b97f4a7c15u;
            return out ^ (out >> 32);
        }
    };
    std::unordered_map<std::array<float, 3>, std::int32_t, Hash> places;
    places.reserve(mesh.positions.size());
    Shell out;
    std::vector<std::int32_t> point(mesh.positions.size());
    for (const mesh::Object& object : mesh.objects) {
        const mesh::Matrix4& m = object.transform;
        const Vec3 x{m[0], m[1], m[2]}, y{m[4], m[5], m[6]}, z{m[8], m[9], m[10]}, origin{m[12], m[13], m[14]};
        const bool mirrored = Dot(x, Cross(y, z)) < 0.0;
        std::ranges::fill(point, -1);
        for (const mesh::Triangle& triangle : object.triangles) {
            Tri t{};
            for (std::size_t k = 0; k < 3; ++k) {
                const std::size_t position = mesh.corners[triangle.corners[k]].position;
                if (point[position] < 0) {
                    const Vec3 p = Wide(mesh.positions[position]), at = (origin + x * p.x + y * p.y + z * p.z) * scale;
                    if (!std::isfinite(at.x) || !std::isfinite(at.y) || !std::isfinite(at.z)) throw SurfaceError("a position is not a number");
                    const std::array<float, 3> key{static_cast<float>(at.x) + 0.0f, static_cast<float>(at.y) + 0.0f, static_cast<float>(at.z) + 0.0f};
                    const auto [place, added] = places.try_emplace(key, static_cast<std::int32_t>(out.points.size()));
                    if (added) out.points.push_back(at);
                    point[position] = place->second;
                }
                t[k] = point[position];
            }
            if (mirrored) std::swap(t[1], t[2]);
            out.triangles.push_back(t);
        }
    }
    if (out.triangles.empty()) throw SurfaceError("the mesh has no triangles");
    return out;
}

std::int32_t MaterialIndex(const Surface& surface, const std::optional<std::string>& name) {
    std::string known;
    for (std::size_t i = 0; i < surface.materials.size(); ++i) {
        if (name && surface.materials[i] == *name) return static_cast<std::int32_t>(i);
        known += (i > 0 ? ", " : "") + surface.materials[i];
    }
    if (name) throw SurfaceError("the mesh has no material '" + *name + "'; it has " + known);
    if (surface.materials.size() != 1) throw SurfaceError("the mesh has several materials, name one with --material: " + known);
    return 0;
}

// ── Texels ──────────────────────────────────────────────────────────────────────────────────────

std::array<double, 3> WeightsAt(const std::array<mesh::Float2, 3>& uv, double x, double y) {
    const double ax = double{uv[1].u} - uv[0].u, ay = double{uv[1].v} - uv[0].v;
    const double bx = double{uv[2].u} - uv[0].u, by = double{uv[2].v} - uv[0].v;
    const double px = x - uv[0].u, py = 1.0 - y - uv[0].v, area = ax * by - ay * bx;
    const double b = (px * by - py * bx) / area, c = (ax * py - ay * px) / area;
    return {1.0 - b - c, b, c};
}

namespace {

/// The point of the triangle for one a hair outside.
std::array<double, 3> Within(std::array<double, 3> w) {
    for (double& each : w) each = std::max(each, 0.0);
    const double sum = w[0] + w[1] + w[2];
    for (double& each : w) each /= sum;
    return w;
}

}  // namespace

std::array<double, 3> Texels::Weights(const Surface& surface, std::uint32_t texel) const {
    return Within(WeightsAt(surface.uv[U(triangle[texel])], (texel % size + 0.5) / size, (texel / size + 0.5) / size));
}

std::optional<Texels::Place> Texels::At(const Surface& surface, std::uint32_t texel, double dx, double dy) const {
    const std::int64_t column = texel % size, row = texel / size;
    const double x = (static_cast<double>(column) + 0.5 + dx) / size, y = (static_cast<double>(row) + 0.5 + dy) / size;
    std::int32_t tried = -1;
    for (const std::int64_t down : {0, -1, 1}) {
        for (const std::int64_t right : {0, -1, 1}) {
            const std::int64_t c = column + right, r = row + down;
            if (c < 0 || r < 0 || c >= size || r >= size) continue;
            const std::int32_t t = triangle[static_cast<std::size_t>(r * size + c)];
            if (t < 0 || t == tried) continue;
            tried = t;
            const std::array<double, 3> w = WeightsAt(surface.uv[U(t)], x, y);
            if (std::min({w[0], w[1], w[2]}) > -1e-9) return Place{U(t), Within(w)};
        }
    }
    return std::nullopt;
}

Texels Rasterize(const Surface& surface, std::int32_t material, std::uint32_t size,
                 const std::function<void(std::uint32_t texel, std::int32_t owner, std::int32_t other)>& shared) {
    Texels out;
    out.size = size;
    out.triangle.assign(std::size_t{size} * size, -1);
    for (std::size_t t = 0; t < surface.triangles.size(); ++t) {
        if (surface.material[t] != material) continue;
        std::array<double, 3> x{}, y{};
        for (std::size_t k = 0; k < 3; ++k) {
            x[k] = double{surface.uv[t][k].u} * size;
            y[k] = (1.0 - double{surface.uv[t][k].v}) * size;
        }
        double area = (x[1] - x[0]) * (y[2] - y[0]) - (y[1] - y[0]) * (x[2] - x[0]);
        if (!(std::abs(area) > 1e-12)) continue;
        if (area < 0.0) {
            std::swap(x[1], x[2]);
            std::swap(y[1], y[2]);
            area = -area;
        }
        const auto first = [size](double v) { return static_cast<std::int64_t>(std::clamp(std::ceil(v - 0.5), 0.0, static_cast<double>(size))); };
        const auto last = [size](double v) { return static_cast<std::int64_t>(std::clamp(std::floor(v - 0.5), -1.0, static_cast<double>(size) - 1.0)); };
        const std::int64_t left = first(std::min({x[0], x[1], x[2]})), right = last(std::max({x[0], x[1], x[2]}));
        const std::int64_t top = first(std::min({y[0], y[1], y[2]})), bottom = last(std::max({y[0], y[1], y[2]}));
        for (std::int64_t row = top; row <= bottom; ++row) {
            for (std::int64_t column = left; column <= right; ++column) {
                bool inside = true;
                for (std::size_t k = 0; k < 3 && inside; ++k) {
                    const std::size_t n = (k + 1) % 3;
                    inside = (x[n] - x[k]) * (static_cast<double>(row) + 0.5 - y[k]) - (y[n] - y[k]) * (static_cast<double>(column) + 0.5 - x[k]) >= 0.0;
                }
                if (!inside) continue;
                const auto texel = static_cast<std::uint32_t>(row * size + column);
                std::int32_t& owner = out.triangle[texel];
                if (owner < 0) {
                    owner = static_cast<std::int32_t>(t);
                } else if (shared) {
                    shared(texel, owner, static_cast<std::int32_t>(t));
                }
            }
        }
    }
    for (std::size_t i = 0; i < out.triangle.size(); ++i) {
        if (out.triangle[i] >= 0) out.covered.push_back(static_cast<std::uint32_t>(i));
    }
    if (out.covered.empty()) throw SurfaceError("no texel of the sheet shows the material");
    return out;
}

std::vector<std::uint32_t> NearestTexels(const Texels& texels, std::uint32_t reach) {
    const std::int64_t size = texels.size, most = reach;
    const auto covered = [&](std::int64_t x, std::int64_t y) { return texels.triangle[static_cast<std::size_t>(y * size + x)] >= 0; };
    // The nearest covered row of the same column, then the best column of the row.
    std::vector<std::int32_t> rows(texels.triangle.size(), -1);
    ForRanges(texels.size, [&](std::size_t from, std::size_t to) {
        for (auto x = static_cast<std::int64_t>(from); x < static_cast<std::int64_t>(to); ++x) {
            const auto pass = [&](std::int64_t y, std::int64_t step) {
                for (std::int64_t seen = -1; y >= 0 && y < size; y += step) {
                    if (covered(x, y)) seen = y;
                    std::int32_t& row = rows[static_cast<std::size_t>(y * size + x)];
                    if (seen >= 0 && std::abs(seen - y) <= most && (row < 0 || std::abs(seen - y) < std::abs(row - y))) row = static_cast<std::int32_t>(seen);
                }
            };
            pass(0, 1);
            pass(size - 1, -1);
        }
    });
    std::vector<std::uint32_t> out(texels.triangle.size(), kNoTexel);
    ForRanges(texels.size, [&](std::size_t from, std::size_t to) {
        for (auto y = static_cast<std::int64_t>(from); y < static_cast<std::int64_t>(to); ++y) {
            for (std::int64_t x = 0; x < size; ++x) {
                std::uint32_t& nearest = out[static_cast<std::size_t>(y * size + x)];
                if (covered(x, y)) {
                    nearest = static_cast<std::uint32_t>(y * size + x);
                    continue;
                }
                std::int64_t best = most * most + 1;
                for (std::int64_t c = std::max<std::int64_t>(0, x - most); c <= std::min(size - 1, x + most); ++c) {
                    const std::int64_t row = rows[static_cast<std::size_t>(y * size + c)];
                    if (row < 0) continue;
                    const std::int64_t d = (c - x) * (c - x) + (row - y) * (row - y);
                    if (d < best) {
                        best = d;
                        nearest = static_cast<std::uint32_t>(row * size + c);
                    }
                }
            }
        }
    });
    return out;
}

void ForRanges(std::size_t count, const std::function<void(std::size_t, std::size_t)>& body) {
    const unsigned workers = uv::Workers();
    const std::size_t range = std::max<std::size_t>(1, count / (std::size_t{workers} * 8));
    uv::ParallelFor((count + range - 1) / range, workers, [&](std::size_t i) { body(i * range, std::min(count, (i + 1) * range)); });
}

}  // namespace uzp::surface
