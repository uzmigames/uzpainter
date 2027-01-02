#include "surface/placing.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <numbers>
#include <numeric>
#include <tuple>
#include <utility>

#include "surface/sampling.h"

namespace uzp::surface {

namespace {

constexpr double kFarthestCm = 1.0;  ///< from the point of a picture to the mesh

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }

}  // namespace

Skin::Skin(const Surface& surface, std::int32_t material) : facing(surface.triangles.size()), around(surface.points.size()) {
    for (std::size_t t = 0; t < surface.triangles.size(); ++t) {
        const std::array<Vec3, 3> p = surface.Corners(t);
        const Vec3 across = Cross(p[1] - p[0], p[2] - p[0]);
        if (surface.material[t] != material || !(Length(across) > 0.0)) continue;
        facing[t] = Unit(across);
        // The normals say which side is out: a mirrored part has its corners the other way round.
        if (Dot(facing[t], surface.normals[t][0] + surface.normals[t][1] + surface.normals[t][2]) < 0.0) facing[t] = facing[t] * -1.0;
        triangles.push_back(static_cast<std::int32_t>(t));
        for (const std::int32_t point : surface.triangles[t]) around[U(point)].push_back(static_cast<std::int32_t>(t));
    }
}

NearestPoint Skin::Nearest(const Surface& surface) const {
    std::vector<std::array<Vec3, 3>> corners;
    for (const std::int32_t t : triangles) corners.push_back(surface.Corners(U(t)));
    return NearestPoint(std::move(corners));
}

Foot FootAt(const Surface& surface, const Skin& skin, const NearestPoint& nearest, Vec3 at, Vec3 up, double turn) {
    const NearestPoint::Hit hit = nearest.Find(at, 1e9);
    if (hit.triangle < 0) throw SurfaceError("the mesh has no surface to lay it on");
    if (hit.distance > kFarthestCm) {
        throw SurfaceError(std::format("'at' is {:.1f} mm from the mesh, and it may be {:.0f} mm at most", hit.distance * 10.0, kFarthestCm * 10.0));
    }
    Foot out;
    out.triangle = U(skin.triangles[U(hit.triangle)]);
    out.at = Blend(surface.Corners(out.triangle), hit.weights);
    out.normal = Unit(Blend(surface.normals[out.triangle], hit.weights));
    if (!(Length(out.normal) > 0.0)) out.normal = skin.facing[out.triangle];
    const Vec3 top = Unit(up), flat = top - out.normal * Dot(top, out.normal);
    if (!(Length(flat) > 0.05)) throw SurfaceError("'up' points along the normal of the surface there: give another direction for the top of the picture");
    const Vec3 y = Unit(flat), x = Cross(y, out.normal);
    const double angle = turn * std::numbers::pi / 180.0;
    out.x = x * std::cos(angle) + y * std::sin(angle);
    out.y = y * std::cos(angle) - x * std::sin(angle);
    return out;
}

std::vector<double> SheetSides(const Surface& surface, const std::vector<std::int32_t>& triangles) {
    std::vector<std::size_t> root(triangles.size());
    std::iota(root.begin(), root.end(), std::size_t{0});
    const auto top = [&](std::size_t i) {
        while (root[i] != i) i = root[i] = root[root[i]];
        return i;
    };
    std::map<std::tuple<std::int32_t, float, float>, std::size_t> corners;
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        const std::size_t t = U(triangles[i]);
        for (std::size_t k = 0; k < 3; ++k) {
            const auto [same, added] = corners.try_emplace({surface.triangles[t][k], surface.uv[t][k].u, surface.uv[t][k].v}, i);
            if (!added) root[top(i)] = top(same->second);
        }
    }
    std::vector<Area> area(triangles.size());
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        const std::size_t t = U(triangles[i]);
        const std::array<Vec3, 3> p = surface.Corners(t);
        const auto& uv = surface.uv[t];
        area[top(i)].space += 0.5 * Length(Cross(p[1] - p[0], p[2] - p[0]));
        area[top(i)].sheet += 0.5 * std::abs((double{uv[1].u} - uv[0].u) * (double{uv[2].v} - uv[0].v) - (double{uv[1].v} - uv[0].v) * (double{uv[2].u} - uv[0].u));
    }
    std::vector<double> out(triangles.size());
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        const Area& whole = area[top(i)];
        out[i] = whole.sheet > 0.0 ? std::sqrt(whole.space / whole.sheet) : 0.0;
    }
    return out;
}

}  // namespace uzp::surface
