#pragma once

// The rays of a production bake (`BakeRequest::production`) cast somewhere else than on the
// processor: `BakeRequest::rays` makes a `RayCaster` over the high meshes, and the baker then hands it
// its rays in batches. What a texel covers, where its ray starts and what its hit is worth stay in
// embree_baker.cpp and production_maps.cpp, one code for both ways; a caster only says what the
// rays meet, by the rules stated there. `gpu_rays.h` is the one there is.

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "bake/bake_request.h"

namespace uzp::bake {

/// The ray of one sub-sample from 0 to `far` along `direction`, for the low part `part`.
struct PrimaryRay {
    std::array<float, 3> origin{};
    std::uint32_t part = 0;
    std::array<float, 3> direction{};
    float far = 0.0f;
};

/// What a ray meets first: the high mesh, its triangle, the weights of its second and third corner
/// and the distance.
struct RayMeeting {
    static constexpr std::uint32_t kNothing = 0xFFFFFFFFu;
    std::uint32_t mesh = kNothing;
    std::uint32_t triangle = 0;
    float u = 0.0f;
    float v = 0.0f;
    float t = 0.0f;
};

/// A point of the high surface that secondary rays leave: on `triangle` of `mesh`, with its unit
/// normal. `turn` is the texel's rotation of the sample set (`TexelTurn`, sampling.h), `sub` the
/// number of the sub-sample in the texel and `size` the longest side of the triangle's bounds.
struct RayPoint {
    std::array<float, 3> position{};
    std::uint32_t turn1 = 0;
    std::array<float, 3> normal{};
    std::uint32_t turn2 = 0;
    std::uint32_t mesh = 0;
    std::uint32_t triangle = 0;
    std::uint32_t sub = 0;
    float size = 0.0f;
};

/// The secondary rays of every point, in mesh units; a count of 0 casts none of that kind.
struct RayRules {
    std::uint32_t samples_per_texel = 1;  ///< sub-samples, over which one sample set is spread
    std::uint32_t ao_rays = 0;
    bool ao_cosine = false;
    float ao_near = 0.0f;
    float ao_far = 0.0f;
    std::uint32_t probes = 0;  ///< Curvature (production_maps.h)
    float probe_radius = 0.0f;
    std::uint32_t thickness_rays = 0;
    bool thickness_cosine = false;
    float thickness_cone = 0.0f;  ///< cosine of the cone's half angle
    float thickness_near = 0.0f;
    float thickness_far = 0.0f;
};

/// What the secondary rays of one point sum to.
struct RaySums {
    std::uint32_t escaped = 0;    ///< AO rays that met nothing
    std::uint32_t back = 0;       ///< that met a back face first
    std::uint32_t self = 0;       ///< that met their own triangle first
    std::uint32_t probes = 0;     ///< Curvature probes that met a front face
    float heights = 0.0f;         ///< and the heights they met, over the tangent plane
    float distances = 0.0f;       ///< of the Thickness rays; the farthest for one that met nothing
};

/// Which high meshes the primary rays of each low part may meet, and whose back faces they pass.
struct RayFilter {
    std::vector<std::vector<std::uint8_t>> allowed;  ///< [part][mesh]
    std::vector<std::uint8_t> ignore_back;           ///< [mesh]
};

/// The caster's device failed: the baker starts again on the processor.
struct CasterFailure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class RayCaster {
public:
    virtual ~RayCaster() = default;
    /// One meeting per ray, in order. Throws `CasterFailure` when the device fails.
    virtual std::vector<RayMeeting> Meet(std::span<const PrimaryRay> rays) = 0;
    /// One sum per point, in order. Throws `CasterFailure` when the device fails.
    virtual std::vector<RaySums> Gather(std::span<const RayPoint> points, const RayRules& rules) = 0;
    /// What casts, for the receipt: the graphics card and its driver.
    [[nodiscard]] virtual std::string Device() const = 0;
};

}  // namespace uzp::bake
