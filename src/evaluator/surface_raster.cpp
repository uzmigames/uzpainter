#include "evaluator/surface_raster.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

#include "evaluator/geometry_mask.h"
#include "evaluator/parallel.h"
#include "mesh/texturing_mesh.h"

namespace uzp::evaluator {

namespace {

using D3 = std::array<double, 3>;

D3 Sub(const D3& a, const D3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
D3 Cross(const D3& a, const D3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
double Length(const D3& v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
std::array<float, 3> Narrow(const D3& v) {
    return {static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2])};
}

/// The file's up axis is +z (its import report's `format_details.axes.up`).
bool ZUp(const mesh::TexturingMesh& mesh) {
    const auto axes = mesh.flags.format_details.find("axes");
    if (axes == mesh.flags.format_details.end()) return false;
    const auto* object = std::get_if<core::json::Object>(&axes->second.data);
    if (object == nullptr) return false;
    const auto up = object->find("up");
    return up != object->end() && up->second == core::json::Value("+z");
}

/// A mesh object's points and directions in the Y-up scene.
struct Frame {
    const mesh::Matrix4& m;
    bool zUp;

    [[nodiscard]] D3 Turn(const D3& v) const { return zUp ? D3{v[0], v[2], -v[1]} : v; }
    [[nodiscard]] D3 Point(const mesh::Float3& p) const {
        D3 out{};
        for (size_t r = 0; r < 3; ++r) out[r] = m[r] * p.x + m[4 + r] * p.y + m[8 + r] * p.z + m[12 + r];
        return Turn(out);
    }
    /// The cofactor matrix keeps a normal perpendicular under any transform.
    [[nodiscard]] D3 Normal(const mesh::Float3& n) const {
        const D3 x{m[0], m[1], m[2]};
        const D3 y{m[4], m[5], m[6]};
        const D3 z{m[8], m[9], m[10]};
        const D3 cx = Cross(y, z);
        const D3 cy = Cross(z, x);
        const D3 cz = Cross(x, y);
        const double sign = x[0] * cx[0] + x[1] * cx[1] + x[2] * cx[2] < 0.0 ? -1.0 : 1.0;
        D3 out{};
        for (size_t r = 0; r < 3; ++r) out[r] = sign * (cx[r] * n.x + cy[r] * n.y + cz[r] * n.z);
        const double length = Length(out);
        if (length > 0.0) {
            for (double& c : out) c /= length;
        }
        return Turn(out);
    }
};

/// The lowest and the highest corner of the bounding box of every object of the mesh.
std::pair<D3, D3> BoundsOf(const mesh::TexturingMesh& mesh, bool zUp) {
    D3 lo;
    D3 hi;
    lo.fill(std::numeric_limits<double>::infinity());
    hi.fill(-std::numeric_limits<double>::infinity());
    for (const mesh::Object& object : mesh.objects) {
        const Frame frame{object.transform, zUp};
        for (const mesh::Triangle& triangle : object.triangles) {
            for (const uint32_t corner : triangle.corners) {
                const D3 p = frame.Point(mesh.positions[mesh.corners[corner].position]);
                for (size_t a = 0; a < 3; ++a) {
                    lo[a] = std::min(lo[a], p[a]);
                    hi[a] = std::max(hi[a], p[a]);
                }
            }
        }
    }
    return {lo, hi};
}

double Longest(const D3& lo, const D3& hi) { return std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]}); }

}  // namespace

double LongestSide(const mesh::TexturingMesh& mesh) {
    const auto [lo, hi] = BoundsOf(mesh, ZUp(mesh));
    return Longest(lo, hi);
}

std::shared_ptr<const SurfaceRaster> SurfaceRaster::Rasterize(const mesh::TexturingMesh& mesh,
                                                              const std::string& material, uint32_t width,
                                                              uint32_t height) {
    auto raster = std::make_shared<SurfaceRaster>();
    raster->m_width = width;
    raster->m_height = height;
    raster->m_owner.assign(size_t{width} * height, kNearest);
    uint32_t materialIndex = UINT32_MAX;
    for (const mesh::Material& candidate : mesh.materials) {
        if (candidate.name == material) materialIndex = candidate.index;
    }
    const bool zUp = ZUp(mesh);
    const auto [lo, hi] = BoundsOf(mesh, zUp);
    const double extent = Longest(lo, hi);
    if (materialIndex == UINT32_MAX || !(extent > 0.0)) return raster;

    double surfaceArea = 0.0;
    double texelArea = 0.0;
    std::vector<double> stretch;
    for (const mesh::Object& object : mesh.objects) {
        const Frame frame{object.transform, zUp};
        for (const mesh::Triangle& triangle : object.triangles) {
            if (mesh.corners[triangle.corners[0]].material != materialIndex) continue;
            std::array<std::array<float, 2>, 3> uv{};
            std::array<D3, 3> p{};
            std::array<D3, 3> n{};
            for (size_t k = 0; k < 3; ++k) {
                const mesh::Corner& corner = mesh.corners[triangle.corners[k]];
                uv[k] = {corner.uv0.u, corner.uv0.v};
                p[k] = frame.Point(mesh.positions[corner.position]);
                for (size_t a = 0; a < 3; ++a) p[k][a] = (p[k][a] - (lo[a] + hi[a]) / 2.0) / extent;
                n[k] = frame.Normal(corner.normal);
            }
            const D3 face = Cross(Sub(p[1], p[0]), Sub(p[2], p[0]));
            for (D3& normal : n) {
                if (Length(normal) > 0.0) continue;
                const double length = Length(face);  // no authored normal: the face's
                for (size_t a = 0; a < 3; ++a) normal[a] = length > 0.0 ? face[a] / length : (a == 1 ? 1.0 : 0.0);
            }
            // Texel space: columns rightwards, rows downwards.
            const auto column = [&](size_t k) { return static_cast<double>(uv[k][0]) * width; };
            const auto row = [&](size_t k) { return (1.0 - static_cast<double>(uv[k][1])) * height; };
            const double ax = column(1) - column(0);
            const double ay = row(1) - row(0);
            const double bx = column(2) - column(0);
            const double by = row(2) - row(0);
            const double det = ax * by - ay * bx;
            if (det == 0.0) continue;
            Facet facet;
            facet.origin = {static_cast<float>(column(0)), static_cast<float>(row(0))};
            facet.position = Narrow(p[0]);
            facet.normal = Narrow(n[0]);
            const auto slopes = [&](const std::array<D3, 3>& v, std::array<float, 3>& perColumn, std::array<float, 3>& perRow) {
                for (size_t a = 0; a < 3; ++a) {
                    const double da = v[1][a] - v[0][a];
                    const double db = v[2][a] - v[0][a];
                    perColumn[a] = static_cast<float>((da * by - db * ay) / det);
                    perRow[a] = static_cast<float>((db * ax - da * bx) / det);
                }
            };
            slopes(p, facet.positionPerColumn, facet.positionPerRow);
            slopes(n, facet.normalPerColumn, facet.normalPerRow);
            const double area = 0.5 * Length(face);
            const double texels = 0.5 * std::fabs(det);
            surfaceArea += area;
            texelArea += texels;
            const auto index = static_cast<uint32_t>(raster->m_facets.size());
            raster->m_facets.push_back(facet);
            stretch.push_back(area / texels);
            CoveredTexels(uv, width, height, [&](uint32_t col, uint32_t r) { raster->m_owner[raster->Index(col, r)] = index; });
        }
    }
    const double typical = texelArea > 0.0 ? surfaceArea / texelArea : 0.0;
    for (size_t f = 0; f < stretch.size(); ++f) raster->m_facets[f].stretched = stretch[f] > 16.0 * typical;
    raster->FillUncovered();
    return raster;
}

void SurfaceRaster::FillUncovered() {
    const size_t covered = static_cast<size_t>(
        std::count_if(m_owner.begin(), m_owner.end(), [](uint32_t o) { return (o & kNearest) == 0; }));
    if (covered == 0) {
        m_facets.clear();  // nothing to stand on: the surface is empty
        return;
    }
    if (covered == m_owner.size()) return;
    // The exact nearest covered texel: per column the nearest covered row, then along each row the
    // lower envelope of the parabolas (x - c)^2 + d(c)^2.
    constexpr int32_t kNone = std::numeric_limits<int32_t>::max();
    std::vector<int32_t> nearestRow(m_owner.size(), kNone);
    ForEachRange(m_width, [&](size_t first, size_t last) {
        for (size_t x = first; x < last; ++x) {
            int32_t seen = kNone;
            for (uint32_t y = 0; y < m_height; ++y) {
                const size_t t = size_t{y} * m_width + x;
                if ((m_owner[t] & kNearest) == 0) seen = static_cast<int32_t>(y);
                nearestRow[t] = seen;
            }
            seen = kNone;
            for (uint32_t back = m_height; back > 0; --back) {
                const uint32_t y = back - 1;
                const size_t t = size_t{y} * m_width + x;
                if ((m_owner[t] & kNearest) == 0) seen = static_cast<int32_t>(y);
                if (seen == kNone) continue;
                const int32_t above = nearestRow[t];
                if (above == kNone || seen - static_cast<int32_t>(y) < static_cast<int32_t>(y) - above) nearestRow[t] = seen;
            }
        }
    });
    std::vector<uint32_t> filled(m_owner);
    ForEachRange(m_height, [&](size_t first, size_t last) {
        std::vector<uint32_t> site(m_width);
        std::vector<double> from(m_width);
        for (size_t y = first; y < last; ++y) {
            const auto depth = [&](uint32_t x) {
                const double d = nearestRow[y * m_width + x] - static_cast<double>(y);
                return d * d;
            };
            size_t count = 0;
            for (uint32_t x = 0; x < m_width; ++x) {
                if (nearestRow[y * m_width + x] == kNone) continue;
                const double fx = depth(x) + static_cast<double>(x) * x;
                double start = -std::numeric_limits<double>::infinity();
                while (count > 0) {
                    const uint32_t s = site[count - 1];
                    start = (fx - (depth(s) + static_cast<double>(s) * s)) / (2.0 * (static_cast<double>(x) - s));
                    if (start > from[count - 1]) break;
                    --count;
                    start = -std::numeric_limits<double>::infinity();
                }
                site[count] = x;
                from[count] = start;
                ++count;
            }
            size_t k = 0;
            for (uint32_t x = 0; x < m_width; ++x) {
                while (k + 1 < count && from[k + 1] < x) ++k;
                const size_t t = y * m_width + x;
                if ((m_owner[t] & kNearest) == 0) continue;
                const uint32_t s = site[k];
                filled[t] = kNearest | (static_cast<uint32_t>(nearestRow[y * m_width + s]) * m_width + s);
            }
        }
    });
    m_owner = std::move(filled);
}

SurfacePoint SurfaceRaster::At(uint32_t x, uint32_t y) const {
    const uint32_t nearest = NearestCovered(x, y);
    const Facet& facet = m_facets[m_owner[nearest]];
    float column = static_cast<float>(nearest % m_width);
    float row = static_cast<float>(nearest / m_width);
    if (!facet.stretched) {
        const float dx = static_cast<float>(x) - column;
        const float dy = static_cast<float>(y) - row;
        const float distance = std::sqrt(dx * dx + dy * dy);
        const float reach = distance > kSurfaceReach ? kSurfaceReach / distance : 1.0f;
        column += dx * reach;
        row += dy * reach;
    }
    const float dx = column + 0.5f - facet.origin[0];
    const float dy = row + 0.5f - facet.origin[1];
    SurfacePoint point;
    float length = 0.0f;
    for (size_t a = 0; a < 3; ++a) {
        point.position[a] = facet.position[a] + facet.positionPerColumn[a] * dx + facet.positionPerRow[a] * dy;
        point.normal[a] = facet.normal[a] + facet.normalPerColumn[a] * dx + facet.normalPerRow[a] * dy;
        length += point.normal[a] * point.normal[a];
    }
    length = std::sqrt(length);
    for (float& c : point.normal) c = length > 0.0f ? c / length : 0.0f;
    if (length == 0.0f) point.normal[1] = 1.0f;
    point.perColumn = facet.positionPerColumn;
    point.perRow = facet.positionPerRow;
    return point;
}

}  // namespace uzp::evaluator
