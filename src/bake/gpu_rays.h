#pragma once

// The rays of a production bake on the graphics card (ray_caster.h): inline ray queries, of DirectX on
// Windows and of Vulkan on Linux (render/ray_query.h), in two compute kernels, shaders/bake_rays.hlsl. The rays are those of the
// processor's way, in single precision; a ray that grazes an edge may fall on the other side of it.

#include <functional>
#include <memory>
#include <vector>

#include "bake/bake_request.h"
#include "bake/ray_caster.h"

namespace uzp::render {
class Engine;
}

namespace uzp::bake {

/// Makes the caster of one bake over its high meshes on the engine `engine()` gives, or none where that is
/// null, has no device, is not of the system's default backend or has no inline ray queries, or where the card has no room for
/// the meshes: the processor then casts the rays.
RayCasterFactory GpuRays(std::function<std::shared_ptr<render::Engine>()> engine);

}  // namespace uzp::bake
