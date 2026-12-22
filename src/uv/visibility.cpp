#include <cmath>
#include <limits>
#include <memory>
#include <numbers>
#include <string>

#include "bake/embree_api.h"
#include "uv/island.h"

namespace uzp::uv {

namespace {

constexpr int kRays = 96;

/// Even directions on a sphere (a Fibonacci lattice).
std::vector<Vec3> Directions() {
    std::vector<Vec3> out;
    const double turn = std::numbers::pi * (3.0 - std::sqrt(5.0));
    for (int i = 0; i < kRays; ++i) {
        const double z = 1.0 - (2.0 * i + 1.0) / kRays, r = std::sqrt(1.0 - z * z);
        out.push_back({r * std::cos(turn * i), r * std::sin(turn * i), z});
    }
    return out;
}

}  // namespace

std::vector<double> Visibility(const Piece& mesh, const std::vector<Vec3>& from, unsigned workers) {
    std::string error;
    const bake::EmbreeApi* api = bake::LoadEmbree(error);
    if (api == nullptr) throw UvError(error);
    const std::unique_ptr<RTCDeviceTy, decltype(api->releaseDevice)> device(api->newDevice(nullptr), api->releaseDevice);
    if (!device) throw UvError("Embree gives no device");
    const std::unique_ptr<RTCSceneTy, decltype(api->releaseScene)> scene(api->newScene(device.get()), api->releaseScene);
    api->setSceneFlags(scene.get(), RTC_SCENE_FLAG_ROBUST);
    const RTCGeometry geometry = api->newGeometry(device.get(), RTC_GEOMETRY_TYPE_TRIANGLE);
    auto* points = static_cast<float*>(api->setNewGeometryBuffer(geometry, RTC_BUFFER_TYPE_VERTEX, 0, RTC_FORMAT_FLOAT3,
                                                                 3 * sizeof(float), mesh.points.size()));
    auto* corners = static_cast<std::uint32_t*>(api->setNewGeometryBuffer(
        geometry, RTC_BUFFER_TYPE_INDEX, 0, RTC_FORMAT_UINT3, 3 * sizeof(std::uint32_t), mesh.triangles.size()));
    if (points == nullptr || corners == nullptr) {
        api->releaseGeometry(geometry);
        throw UvError("Embree has no memory for the mesh");
    }
    Vec3 low = mesh.points.at(0), high = low;
    for (std::size_t v = 0; v < mesh.points.size(); ++v) {
        const Vec3 p = mesh.points[v];
        points[3 * v] = static_cast<float>(p.x);
        points[3 * v + 1] = static_cast<float>(p.y);
        points[3 * v + 2] = static_cast<float>(p.z);
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    for (std::size_t f = 0; f < mesh.triangles.size(); ++f) {
        for (std::size_t k = 0; k < 3; ++k) corners[3 * f + k] = static_cast<std::uint32_t>(mesh.triangles[f][k]);
    }
    api->commitGeometry(geometry);
    api->attachGeometryByID(scene.get(), geometry, 0);
    api->releaseGeometry(geometry);
    api->commitScene(scene.get());
    const double lift = 1e-4 * Length(high - low);
    const std::vector<Vec3> directions = Directions();
    std::vector<double> out(mesh.triangles.size(), 0.0);
    constexpr std::size_t kBatch = 512;
    ParallelFor((out.size() + kBatch - 1) / kBatch, workers, [&](std::size_t batch) {
        for (std::size_t f = batch * kBatch; f < std::min(out.size(), (batch + 1) * kBatch); ++f) {
            const Vec3 n = Normal(mesh, f);
            const Tri& t = mesh.triangles[f];
            const Vec3 centre = (mesh.points[static_cast<std::size_t>(t[0])] + mesh.points[static_cast<std::size_t>(t[1])] +
                                 mesh.points[static_cast<std::size_t>(t[2])]) * (1.0 / 3.0) + n * lift;
            int cast = 0, open = 0;
            for (const Vec3 d : directions) {
                if (!(Dot(d, n) > 0.0)) continue;
                RTCRayHit ray{};
                ray.ray.org_x = static_cast<float>(centre.x);
                ray.ray.org_y = static_cast<float>(centre.y);
                ray.ray.org_z = static_cast<float>(centre.z);
                ray.ray.dir_x = static_cast<float>(d.x);
                ray.ray.dir_y = static_cast<float>(d.y);
                ray.ray.dir_z = static_cast<float>(d.z);
                ray.ray.tfar = std::numeric_limits<float>::infinity();
                ray.ray.mask = ~0u;
                ray.hit.geomID = RTC_INVALID_GEOMETRY_ID;
                ray.hit.instID[0] = RTC_INVALID_GEOMETRY_ID;
                api->intersect1(scene.get(), &ray, nullptr);
                ++cast;
                open += ray.hit.geomID == RTC_INVALID_GEOMETRY_ID;
            }
            const double sky = cast > 0 ? static_cast<double>(open) / cast : 0.0;
            out[f] = std::pow(0.5 + 0.5 * Dot(n, from[f]), 1.5) * (0.15 + 0.85 * sky);
        }
    });
    return out;
}

}  // namespace uzp::uv
